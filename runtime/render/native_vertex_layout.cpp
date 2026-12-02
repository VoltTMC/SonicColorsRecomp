#include "native_vertex_layout.h"

#include "../gx/gx_state.h"
#include "../gx/vertex_loader.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace NativeVertex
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

uint32_t Align4(uint32_t x) { return (x + 3u) & ~3u; }

uint32_t ComponentsFromGx(const VertexLayout& l)
{
    uint32_t c = 0;
    if (l.posCnt) c |= VC_POS3;
    if (l.nrm) c |= VC_NRM;
    if (l.nrm && l.nrmCnt) c |= VC_NBT;
    if (l.col[0]) c |= VC_COL0;
    if (l.col[1]) c |= VC_COL1;
    if (l.posMtxIdx) c |= VC_POSMTX;
    for (int i = 0; i < 8; i++)
    {
        if (l.tex[i]) c |= VC_TEX0 << i;
        if (l.texMtxIdx[i]) c |= VC_TEXMTX0 << i;
    }
    return c;
}

// Packed stream: only attributes the VS needs. Locations stay stable (HostVertex-era).
// Position + matrix indices are always included (shader transform always uses them).
void FillPackedSchema(Layout& out, uint32_t attribMask)
{
    std::memset(&out, 0, sizeof(out));
    out.binding = 0;
    out.attribMask = attribMask;
    out.rate = InputRate::PerVertex;
    out.schemaVersion = 2;

    uint32_t off = 0;
    auto add = [&](Semantic sem, HostFormat fmt, uint8_t loc, bool present, bool norm) {
        if (out.attrCount >= 16) return;
        off = Align4(off);
        Attribute& a = out.attrs[out.attrCount++];
        a.semantic = sem;
        a.format = fmt;
        a.offset = (uint16_t)off;
        a.location = loc;
        a.present = present ? 1 : 0;
        a.normalized = norm ? 1 : 0;
        off += HostFormatBytes(fmt);
    };

    add(Semantic::Position, HostFormat::F32x3, 0, true, false);
    if (attribMask & VC_NRM)
        add(Semantic::Normal, HostFormat::F32x3, 1, true, false);
    if (attribMask & VC_NBT)
    {
        add(Semantic::Binormal, HostFormat::F32x3, 2, true, false);
        add(Semantic::Tangent, HostFormat::F32x3, 3, true, false);
    }
    if (attribMask & VC_COL0)
        add(Semantic::Color0, HostFormat::Unorm8x4, 4, true, true);
    if (attribMask & VC_COL1)
        add(Semantic::Color1, HostFormat::Unorm8x4, 5, true, true);
    for (int i = 0; i < 8; i++)
    {
        if (attribMask & (VC_TEX0 << i))
            add(static_cast<Semantic>((int)Semantic::TexCoord0 + i), HostFormat::F32x2, (uint8_t)(6 + i),
                true, false);
    }
    // Always pack matrix indices — GLSL transform reads inMtx for every draw.
    const bool anyMtx = (attribMask & VC_POSMTX) != 0 || (attribMask & (0xFFu << 16)) != 0;
    add(Semantic::MatrixIndices, HostFormat::U32x3, 14, anyMtx, false);

    out.stride = Align4(off);
}

const void* HostAttrPtr(const HostVertex& v, Semantic sem)
{
    switch (sem)
    {
    case Semantic::Position: return v.pos;
    case Semantic::Normal: return v.nrm;
    case Semantic::Binormal: return v.bin;
    case Semantic::Tangent: return v.tan;
    case Semantic::Color0: return &v.col[0];
    case Semantic::Color1: return &v.col[1];
    case Semantic::TexCoord0: return v.tex[0];
    case Semantic::TexCoord1: return v.tex[1];
    case Semantic::TexCoord2: return v.tex[2];
    case Semantic::TexCoord3: return v.tex[3];
    case Semantic::TexCoord4: return v.tex[4];
    case Semantic::TexCoord5: return v.tex[5];
    case Semantic::TexCoord6: return v.tex[6];
    case Semantic::TexCoord7: return v.tex[7];
    case Semantic::MatrixIndices: return v.mtx;
    }
    return nullptr;
}

struct Bucket
{
    std::vector<std::unique_ptr<Layout>> entries;
};
std::unordered_map<uint64_t, Bucket> s_intern;
} // namespace

const TranslateStats& Stats() { return s_stats; }

void ResetStats() { s_stats = {}; }

uint32_t HostFormatBytes(HostFormat f)
{
    switch (f)
    {
    case HostFormat::F32x3: return 12;
    case HostFormat::F32x2: return 8;
    case HostFormat::Unorm8x4: return 4;
    case HostFormat::U32x3: return 12;
    }
    return 0;
}

bool FromHostComponents(uint32_t attribMask, Layout& out, std::string* error)
{
    FillPackedSchema(out, attribMask);
    if (out.attrCount == 0 || out.stride == 0 || out.schemaVersion != 2)
    {
        s_stats.fails++;
        if (error) *error = "NativeVertex: invalid packed schema";
        return false;
    }
    for (uint32_t i = 0; i < out.attrCount; i++)
    {
        const Attribute& a = out.attrs[i];
        if ((uint32_t)a.offset + HostFormatBytes(a.format) > out.stride)
        {
            s_stats.fails++;
            if (error) *error = "NativeVertex: attribute exceeds stride";
            return false;
        }
    }
    s_stats.translations++;
    return true;
}

bool FromGxVertexLayout(const VertexLayout& gx, Layout& out, std::string* error)
{
    if (!gx.pos)
    {
        s_stats.fails++;
        if (error) *error = "NativeVertex: GX layout missing position";
        return false;
    }
    if (gx.posFmt > 4 || (gx.nrm && gx.nrmFmt > 4))
    {
        s_stats.fails++;
        if (error) *error = "NativeVertex: unsupported GX component format";
        return false;
    }
    return FromHostComponents(ComponentsFromGx(gx), out, error);
}

bool MatchesShader(const Layout& layout, const NativeShader::VertexProgram& vs, std::string* error)
{
    const uint32_t need = vs.attribMask;
    const uint32_t have = layout.attribMask;
    if (layout.schemaVersion != 2 || layout.stride == 0)
    {
        s_stats.matchFails++;
        if (error) *error = "NativeVertex: layout schema incompatible with shader";
        return false;
    }
    if ((need & ~have) != 0)
    {
        s_stats.matchFails++;
        if (error) *error = "NativeVertex: shader attributes missing from layout";
        return false;
    }
    return true;
}

bool MatchesShader(const Layout& layout, const NativeShader::Program& prog, std::string* error)
{
    return MatchesShader(layout, prog.vs, error);
}

uint64_t Hash(const Layout& l) { return Fnv1a64(&l, sizeof(l)); }

const Layout* Intern(const Layout& l)
{
    const uint64_t h = Hash(l);
    Bucket& b = s_intern[h];
    for (auto& e : b.entries)
    {
        if (*e == l)
        {
            s_stats.cacheHits++;
            return e.get();
        }
        s_stats.collisions++;
    }
    s_stats.cacheMisses++;
    auto owned = std::make_unique<Layout>(l);
    const Layout* p = owned.get();
    b.entries.push_back(std::move(owned));
    s_stats.uniqueLayouts = 0;
    for (auto& kv : s_intern)
        s_stats.uniqueLayouts += kv.second.entries.size();
    return p;
}

bool PackFromHostVertices(const Layout& layout, const HostVertex* src, uint32_t vertCount, void* outBytes,
                          std::string* error)
{
    if (!outBytes || layout.stride == 0 || layout.attrCount == 0 || layout.schemaVersion != 2)
    {
        s_stats.packFails++;
        if (error) *error = "NativeVertex: invalid pack destination/layout";
        return false;
    }
    if (vertCount && !src)
    {
        s_stats.packFails++;
        if (error) *error = "NativeVertex: null source vertices";
        return false;
    }
    const uint64_t outTotal = (uint64_t)layout.stride * (uint64_t)vertCount;
    if (vertCount && outTotal / layout.stride != vertCount)
    {
        s_stats.packFails++;
        if (error) *error = "NativeVertex: pack size overflow";
        return false;
    }

    auto* dstBase = static_cast<uint8_t*>(outBytes);
    for (uint32_t v = 0; v < vertCount; v++)
    {
        uint8_t* dv = dstBase + (size_t)v * layout.stride;
        std::memset(dv, 0, layout.stride);
        const HostVertex& hv = src[v];
        for (uint32_t i = 0; i < layout.attrCount; i++)
        {
            const Attribute& a = layout.attrs[i];
            const void* sp = HostAttrPtr(hv, a.semantic);
            const uint32_t n = HostFormatBytes(a.format);
            if (!sp || (uint32_t)a.offset + n > layout.stride)
            {
                s_stats.packFails++;
                if (error) *error = "NativeVertex: pack attribute OOB";
                return false;
            }
            std::memcpy(dv + a.offset, sp, n);
        }
    }
    s_stats.packs++;
    s_stats.packBytesIn += (uint64_t)vertCount * sizeof(HostVertex);
    s_stats.packBytesOut += outTotal;
    return true;
}

void CaptureInputSnapshotFromParts(int vat, const VertexLayout& layout, const uint32_t arrayBaseEa[12],
                                   const uint32_t arrayStride[12], uint32_t matIndexA, uint32_t matIndexB,
                                   InputSnapshot& out)
{
    std::memset(&out, 0, sizeof(out));
    out.schemaVersion = 1;
    out.sealed = 1;
    out.vat = (uint8_t)(vat & 7);
    // Value-copy VCD/VAT-resolved layout (already computed at draw boundary).
    out.layout = layout;
    for (int i = 0; i < 12; i++)
    {
        out.arrayBaseEa[i] = arrayBaseEa[i];
        out.arrayStride[i] = arrayStride[i];
    }
    out.defaultMtx[0] = (uint8_t)(matIndexA & 63);
    out.defaultMtx[1] = (uint8_t)((matIndexA >> 6) & 63);
    out.defaultMtx[2] = (uint8_t)((matIndexA >> 12) & 63);
    out.defaultMtx[3] = (uint8_t)((matIndexA >> 18) & 63);
    out.defaultMtx[4] = (uint8_t)((matIndexA >> 24) & 63);
    out.defaultMtx[5] = (uint8_t)(matIndexB & 63);
    out.defaultMtx[6] = (uint8_t)((matIndexB >> 6) & 63);
    out.defaultMtx[7] = (uint8_t)((matIndexB >> 12) & 63);
    out.defaultMtx[8] = (uint8_t)((matIndexB >> 18) & 63);
    s_stats.inputCaptures++;
}

uint64_t Hash(const InputSnapshot& snap) { return Fnv1a64(&snap, sizeof(snap)); }

} // namespace NativeVertex
