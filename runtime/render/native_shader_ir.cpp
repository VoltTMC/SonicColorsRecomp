#include "native_shader_ir.h"

#include "../gx/shadergen.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace NativeShader
{
namespace
{
TranslateStats s_stats{};

uint64_t Fnv1a64(const void* data, size_t n, uint64_t h = 14695981039346656037ull)
{
    const auto* p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

LightChannel DecodeChan(uint32_t r)
{
    LightChannel c;
    std::memset(&c, 0, sizeof(c)); // canonical padding for memcmp identity
    c.matFromVertex = (r & 1) != 0;
    c.lightingEnable = (r & 2) != 0;
    c.ambFromVertex = (r & 0x40) != 0;
    c.lightMask = (uint8_t)(((r >> 2) & 0xF) | (((r >> 11) & 0xF) << 4));
    c.diffuseMode = (uint8_t)((r >> 7) & 3);
    c.attnMode = (uint8_t)((r >> 9) & 3);
    return c;
}

TexGen DecodeTexGen(uint32_t info, uint32_t post, bool dualTex)
{
    TexGen t;
    std::memset(&t, 0, sizeof(t));
    t.projectionStq = ((info >> 1) & 1) != 0;
    t.inputFormAbc1 = ((info >> 2) & 1) != 0;
    const uint32_t type = (info >> 4) & 7;
    t.type = type == 1   ? TexGenType::Emboss
             : type == 2 ? TexGenType::Color0
             : type == 3 ? TexGenType::Color1
                         : TexGenType::Matrix;
    t.srcRow = (uint8_t)((info >> 7) & 31);
    t.embossSrc = (uint8_t)((info >> 12) & 7);
    t.embossLight = (uint8_t)((info >> 15) & 7);
    t.dualTex = dualTex && t.type == TexGenType::Matrix;
    if (t.dualTex)
    {
        t.postMtxBase = (uint8_t)((post & 0x3F) * 4);
        t.postNormalize = ((post >> 8) & 1) != 0;
    }
    return t;
}
} // namespace

const TranslateStats& Stats() { return s_stats; }

void ResetStats() { s_stats = {}; }

bool FromGxKeys(const VSKey& vs, const PSKey& ps, Program& out, std::string* error)
{
    std::memset(&out, 0, sizeof(out)); // canonical zero padding for identity/hash
    if (vs.numTexGens > 8 || ps.numTexGens > 8 || ps.numTevStages > 16 || ps.numIndStages > 4)
    {
        s_stats.fails++;
        if (error) *error = "NativeShader: stage counts out of range";
        return false;
    }

    out.schemaVersion = 1;
    out.reserved = 0;
    out.vs.attribMask = vs.components;
    out.vs.numTexGens = vs.numTexGens;
    out.vs.numColorChans = vs.numColorChans;
    const bool dual = vs.dualTex != 0;
    for (int j = 0; j < 2; j++)
    {
        out.vs.color[j] = DecodeChan(vs.chan[j]);
        out.vs.alpha[j] = DecodeChan(vs.chan[j + 2]);
    }
    for (uint32_t i = 0; i < vs.numTexGens; i++)
        out.vs.texGens[i] = DecodeTexGen(vs.texMtxInfo[i], vs.postMtxInfo[i], dual);

    out.ps.numTevStages = ps.numTevStages;
    out.ps.numTexGens = ps.numTexGens;
    out.ps.numIndStages = ps.numIndStages;
    out.ps.alphaComp0 = (uint8_t)(ps.alphaFunc & 7);
    out.ps.alphaComp1 = (uint8_t)((ps.alphaFunc >> 3) & 7);
    out.ps.alphaLogic = (uint8_t)((ps.alphaFunc >> 6) & 3);
    out.ps.zTexType = (uint8_t)(ps.zTexType & 3);
    out.ps.zTexOp = (uint8_t)((ps.zTexType >> 2) & 3);
    out.ps.fogSel = (uint8_t)(ps.fogType & 7);
    out.ps.fogPerspective = ((ps.fogType >> 3) & 1) != 0;
    out.ps.fogRangeAdj = ((ps.fogType >> 4) & 1) != 0;
    out.ps.pixelFormat = (uint8_t)ps.pixelFormat;
    out.ps.dstAlphaEnable = ps.dstAlphaEnable != 0;
    out.ps.perPixelDepth = ps.perPixelDepth != 0;
    out.ps.texIsDepthMask = ps.texIsDepth;

    for (uint32_t is = 0; is < ps.numIndStages && is < 4; is++)
    {
        out.ps.ind[is].texmap = (uint8_t)((ps.indOrder >> (6 * is)) & 7);
        out.ps.ind[is].texcoord = (uint8_t)((ps.indOrder >> (6 * is + 3)) & 7);
    }

    for (uint32_t t = 0; t < 4; t++)
    {
        const uint32_t rg = ps.ksel[t * 2];
        const uint32_t ba = ps.ksel[t * 2 + 1];
        out.ps.swap[t][0] = (uint8_t)(rg & 3);
        out.ps.swap[t][1] = (uint8_t)((rg >> 2) & 3);
        out.ps.swap[t][2] = (uint8_t)(ba & 3);
        out.ps.swap[t][3] = (uint8_t)((ba >> 2) & 3);
    }

    for (uint32_t n = 0; n < ps.numTevStages; n++)
    {
        TevStage& st = out.ps.stages[n];
        const uint32_t ord = (ps.tevOrder[n / 2] >> ((n & 1) * 12)) & 0xFFF;
        st.texmap = (uint8_t)(ord & 7);
        st.texcoord = (uint8_t)((ord >> 3) & 7);
        st.texEnable = ((ord >> 6) & 1) != 0;
        st.rasChannel = (uint8_t)((ord >> 7) & 7);

        const uint32_t ind = ps.tevInd[n];
        st.indBt = (uint8_t)(ind & 3);
        st.indFmt = (uint8_t)((ind >> 2) & 3);
        st.indBias = (uint8_t)((ind >> 4) & 7);
        st.indBs = (uint8_t)((ind >> 7) & 3);
        st.indMid = (uint8_t)((ind >> 9) & 15);
        st.indSw = (uint8_t)((ind >> 13) & 7);
        st.indTw = (uint8_t)((ind >> 16) & 7);
        st.indAddPrev = ((ind >> 20) & 1) != 0;

        const uint32_t cc = ps.colorComb[n], ac = ps.alphaComb[n];
        st.colorA = (uint8_t)((cc >> 12) & 15);
        st.colorB = (uint8_t)((cc >> 8) & 15);
        st.colorC = (uint8_t)((cc >> 4) & 15);
        st.colorD = (uint8_t)(cc & 15);
        st.alphaA = (uint8_t)((ac >> 13) & 7);
        st.alphaB = (uint8_t)((ac >> 10) & 7);
        st.alphaC = (uint8_t)((ac >> 7) & 7);
        st.alphaD = (uint8_t)((ac >> 4) & 7);
        st.rasSwap = (uint8_t)(ac & 3);
        st.texSwap = (uint8_t)((ac >> 2) & 3);
        st.colorBias = (uint8_t)((cc >> 16) & 3);
        st.colorOp = (uint8_t)((cc >> 18) & 1);
        st.colorClamp = (uint8_t)((cc >> 19) & 1);
        st.colorScale = (uint8_t)((cc >> 20) & 3);
        st.colorDest = (uint8_t)((cc >> 22) & 3);
        st.alphaBias = (uint8_t)((ac >> 16) & 3);
        st.alphaOp = (uint8_t)((ac >> 18) & 1);
        st.alphaClamp = (uint8_t)((ac >> 19) & 1);
        st.alphaScale = (uint8_t)((ac >> 20) & 3);
        st.alphaDest = (uint8_t)((ac >> 22) & 3);

        const uint32_t ks = ps.ksel[n / 2];
        st.konstColorSel = (uint8_t)((n & 1) ? (ks >> 14) & 31 : (ks >> 4) & 31);
        st.konstAlphaSel = (uint8_t)((n & 1) ? (ks >> 19) & 31 : (ks >> 9) & 31);
    }

    s_stats.translations++;
    return true;
}

uint64_t Hash(const Program& p) { return Fnv1a64(&p, sizeof(p)); }
uint64_t Hash(const VertexProgram& vs) { return Fnv1a64(&vs, sizeof(vs)); }
uint64_t Hash(const PixelProgram& ps) { return Fnv1a64(&ps, sizeof(ps)); }

namespace
{
std::unordered_map<uint64_t, std::unique_ptr<Program>> s_intern;
uint64_t s_internGen = 0;
} // namespace

const Program* Intern(const Program& p)
{
    const uint64_t h = Hash(p);
    auto it = s_intern.find(h);
    if (it != s_intern.end() && it->second && *it->second == p)
    {
        s_stats.cacheHits++;
        return it->second.get();
    }
    if (it != s_intern.end() && it->second && *it->second != p)
    {
        s_stats.collisions++;
        for (auto& kv : s_intern)
        {
            if (kv.second && *kv.second == p)
            {
                s_stats.cacheHits++;
                return kv.second.get();
            }
        }
    }
    s_stats.cacheMisses++;
    auto owned = std::make_unique<Program>(p);
    const Program* ptr = owned.get();
    uint64_t store = h;
    if (it != s_intern.end() && it->second && *it->second != p)
    {
        store = h ^ (++s_internGen) ^ 0xA7F0A7F0A7F0A7F0ull;
        while (s_intern.count(store))
            store ^= (store << 1) | 1;
    }
    s_intern[store] = std::move(owned);
    s_stats.uniquePrograms = s_intern.size();
    return ptr;
}

std::string GenerateVertexGlsl(const Program& p) { return GenerateVertexGlsl(p.vs); }
std::string GeneratePixelGlsl(const Program& p) { return GeneratePixelGlsl(p.ps); }

} // namespace NativeShader
