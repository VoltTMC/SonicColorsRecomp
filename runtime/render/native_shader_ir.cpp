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

void SnapshotFromGxKeys(const VSKey& vs, const PSKey& ps, MaterialSnapshot& out)
{
    std::memset(&out, 0, sizeof(out));
    out.schemaVersion = 1;
    out.sealed = 1;
    out.components = vs.components;
    out.numTexGens = vs.numTexGens;
    out.dualTex = vs.dualTex;
    std::memcpy(out.texMtxInfo, vs.texMtxInfo, sizeof(out.texMtxInfo));
    std::memcpy(out.postMtxInfo, vs.postMtxInfo, sizeof(out.postMtxInfo));
    std::memcpy(out.chan, vs.chan, sizeof(out.chan));
    out.numColorChans = vs.numColorChans;
    out.numTevStages = ps.numTevStages;
    out.psNumTexGens = ps.numTexGens;
    out.numIndStages = ps.numIndStages;
    std::memcpy(out.colorComb, ps.colorComb, sizeof(out.colorComb));
    std::memcpy(out.alphaComb, ps.alphaComb, sizeof(out.alphaComb));
    std::memcpy(out.tevOrder, ps.tevOrder, sizeof(out.tevOrder));
    std::memcpy(out.tevInd, ps.tevInd, sizeof(out.tevInd));
    std::memcpy(out.ksel, ps.ksel, sizeof(out.ksel));
    out.indOrder = ps.indOrder;
    out.alphaFunc = ps.alphaFunc;
    out.zTexType = ps.zTexType;
    out.fogType = ps.fogType;
    out.pixelFormat = ps.pixelFormat;
    out.dstAlphaEnable = ps.dstAlphaEnable;
    out.perPixelDepth = ps.perPixelDepth;
    out.texIsDepth = ps.texIsDepth;
}

void GxKeysFromSnapshot(const MaterialSnapshot& snap, VSKey& vs, PSKey& ps)
{
    std::memset(&vs, 0, sizeof(vs));
    std::memset(&ps, 0, sizeof(ps));
    vs.components = snap.components;
    vs.numTexGens = snap.numTexGens;
    vs.dualTex = snap.dualTex;
    std::memcpy(vs.texMtxInfo, snap.texMtxInfo, sizeof(vs.texMtxInfo));
    std::memcpy(vs.postMtxInfo, snap.postMtxInfo, sizeof(vs.postMtxInfo));
    std::memcpy(vs.chan, snap.chan, sizeof(vs.chan));
    vs.numColorChans = snap.numColorChans;
    ps.numTevStages = snap.numTevStages;
    ps.numTexGens = snap.psNumTexGens;
    ps.numIndStages = snap.numIndStages;
    std::memcpy(ps.colorComb, snap.colorComb, sizeof(ps.colorComb));
    std::memcpy(ps.alphaComb, snap.alphaComb, sizeof(ps.alphaComb));
    std::memcpy(ps.tevOrder, snap.tevOrder, sizeof(ps.tevOrder));
    std::memcpy(ps.tevInd, snap.tevInd, sizeof(ps.tevInd));
    std::memcpy(ps.ksel, snap.ksel, sizeof(ps.ksel));
    ps.indOrder = snap.indOrder;
    ps.alphaFunc = snap.alphaFunc;
    ps.zTexType = snap.zTexType;
    ps.fogType = snap.fogType;
    ps.pixelFormat = snap.pixelFormat;
    ps.dstAlphaEnable = snap.dstAlphaEnable;
    ps.perPixelDepth = snap.perPixelDepth;
    ps.texIsDepth = snap.texIsDepth;
}

bool FromMaterialSnapshot(const MaterialSnapshot& snap, Program& out, std::string* error)
{
    std::memset(&out, 0, sizeof(out)); // canonical zero padding for identity/hash
    if (snap.numTexGens > 8 || snap.psNumTexGens > 8 || snap.numTevStages > 16 || snap.numIndStages > 4)
    {
        s_stats.fails++;
        if (error) *error = "NativeShader: stage counts out of range";
        return false;
    }

    out.schemaVersion = 1;
    out.reserved = 0;
    out.vs.attribMask = snap.components;
    out.vs.numTexGens = snap.numTexGens;
    out.vs.numColorChans = snap.numColorChans;
    const bool dual = snap.dualTex != 0;
    for (int j = 0; j < 2; j++)
    {
        out.vs.color[j] = DecodeChan(snap.chan[j]);
        out.vs.alpha[j] = DecodeChan(snap.chan[j + 2]);
    }
    for (uint32_t i = 0; i < snap.numTexGens; i++)
        out.vs.texGens[i] = DecodeTexGen(snap.texMtxInfo[i], snap.postMtxInfo[i], dual);

    out.ps.numTevStages = snap.numTevStages;
    out.ps.numTexGens = snap.psNumTexGens;
    out.ps.numIndStages = snap.numIndStages;
    out.ps.alphaComp0 = (uint8_t)(snap.alphaFunc & 7);
    out.ps.alphaComp1 = (uint8_t)((snap.alphaFunc >> 3) & 7);
    out.ps.alphaLogic = (uint8_t)((snap.alphaFunc >> 6) & 3);
    out.ps.zTexType = (uint8_t)(snap.zTexType & 3);
    out.ps.zTexOp = (uint8_t)((snap.zTexType >> 2) & 3);
    out.ps.fogSel = (uint8_t)(snap.fogType & 7);
    out.ps.fogPerspective = ((snap.fogType >> 3) & 1) != 0;
    out.ps.fogRangeAdj = ((snap.fogType >> 4) & 1) != 0;
    out.ps.pixelFormat = (uint8_t)snap.pixelFormat;
    out.ps.dstAlphaEnable = snap.dstAlphaEnable != 0;
    out.ps.perPixelDepth = snap.perPixelDepth != 0;
    out.ps.texIsDepthMask = snap.texIsDepth;

    for (uint32_t is = 0; is < snap.numIndStages && is < 4; is++)
    {
        out.ps.ind[is].texmap = (uint8_t)((snap.indOrder >> (6 * is)) & 7);
        out.ps.ind[is].texcoord = (uint8_t)((snap.indOrder >> (6 * is + 3)) & 7);
    }

    for (uint32_t t = 0; t < 4; t++)
    {
        const uint32_t rg = snap.ksel[t * 2];
        const uint32_t ba = snap.ksel[t * 2 + 1];
        out.ps.swap[t][0] = (uint8_t)(rg & 3);
        out.ps.swap[t][1] = (uint8_t)((rg >> 2) & 3);
        out.ps.swap[t][2] = (uint8_t)(ba & 3);
        out.ps.swap[t][3] = (uint8_t)((ba >> 2) & 3);
    }

    for (uint32_t n = 0; n < snap.numTevStages; n++)
    {
        TevStage& st = out.ps.stages[n];
        const uint32_t ord = (snap.tevOrder[n / 2] >> ((n & 1) * 12)) & 0xFFF;
        st.texmap = (uint8_t)(ord & 7);
        st.texcoord = (uint8_t)((ord >> 3) & 7);
        st.texEnable = ((ord >> 6) & 1) != 0;
        st.rasChannel = (uint8_t)((ord >> 7) & 7);

        const uint32_t ind = snap.tevInd[n];
        st.indBt = (uint8_t)(ind & 3);
        st.indFmt = (uint8_t)((ind >> 2) & 3);
        st.indBias = (uint8_t)((ind >> 4) & 7);
        st.indBs = (uint8_t)((ind >> 7) & 3);
        st.indMid = (uint8_t)((ind >> 9) & 15);
        st.indSw = (uint8_t)((ind >> 13) & 7);
        st.indTw = (uint8_t)((ind >> 16) & 7);
        st.indAddPrev = ((ind >> 20) & 1) != 0;

        const uint32_t cc = snap.colorComb[n], ac = snap.alphaComb[n];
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

        const uint32_t ks = snap.ksel[n / 2];
        st.konstColorSel = (uint8_t)((n & 1) ? (ks >> 14) & 31 : (ks >> 4) & 31);
        st.konstAlphaSel = (uint8_t)((n & 1) ? (ks >> 19) & 31 : (ks >> 9) & 31);
    }

    s_stats.translations++;
    return true;
}

bool FromGxKeys(const VSKey& vs, const PSKey& ps, Program& out, std::string* error)
{
    // Diagnostic / test oracle only — normal SealMaterial uses FromMaterialSnapshot.
    MaterialSnapshot snap{};
    SnapshotFromGxKeys(vs, ps, snap);
    return FromMaterialSnapshot(snap, out, error);
}

uint64_t Hash(const Program& p) { return Fnv1a64(&p, sizeof(p)); }
uint64_t Hash(const VertexProgram& vs) { return Fnv1a64(&vs, sizeof(vs)); }
uint64_t Hash(const PixelProgram& ps) { return Fnv1a64(&ps, sizeof(ps)); }
uint64_t Hash(const MaterialSnapshot& snap) { return Fnv1a64(&snap, sizeof(snap)); }

namespace
{
std::unordered_map<uint64_t, std::unique_ptr<Program>> s_intern;
uint64_t s_internGen = 0;
} // namespace

void ResolveVsPsHashes(const Program* prog, uint64_t& vsHash, uint64_t& psHash, IrHashCache& cache,
                       bool reuse)
{
    if (!prog)
    {
        cache.prog = nullptr;
        cache.vsHash = 0;
        cache.psHash = 0;
        vsHash = 0;
        psHash = 0;
        return;
    }
    if (reuse && cache.prog == prog)
    {
        vsHash = cache.vsHash;
        psHash = cache.psHash;
        cache.hits++;
        return;
    }
    vsHash = Hash(prog->vs);
    psHash = Hash(prog->ps);
    cache.prog = prog;
    cache.vsHash = vsHash;
    cache.psHash = psHash;
    cache.misses++;
}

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
