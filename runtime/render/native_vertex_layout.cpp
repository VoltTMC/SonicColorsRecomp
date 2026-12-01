#include "native_vertex_layout.h"

#include "../gx/gx_state.h"
#include "../gx/vertex_loader.h" // HostVertex + VC_* (header-only for layout schema)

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

// Mirror VertexLoader_Components without linking vertex_loader.cpp (unit-test friendly).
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

void FillHostSchema(Layout& out, uint32_t attribMask)
{
    std::memset(&out, 0, sizeof(out));
    out.stride = (uint32_t)sizeof(HostVertex);
    out.binding = 0;
    out.attribMask = attribMask;
    out.rate = InputRate::PerVertex;
    out.schemaVersion = 1;

    auto add = [&](Semantic sem, HostFormat fmt, uint16_t off, uint8_t loc, bool present, bool norm) {
        if (out.attrCount >= 16) return;
        Attribute& a = out.attrs[out.attrCount++];
        a.semantic = sem;
        a.format = fmt;
        a.offset = off;
        a.location = loc;
        a.present = present ? 1 : 0;
        a.normalized = norm ? 1 : 0;
    };

    // Locations match the historical Vulkan HostVertex binding (GetOrCreatePipe).
    add(Semantic::Position, HostFormat::F32x3, (uint16_t)offsetof(HostVertex, pos), 0, true, false);
    add(Semantic::Normal, HostFormat::F32x3, (uint16_t)offsetof(HostVertex, nrm), 1,
        (attribMask & VC_NRM) != 0, false);
    add(Semantic::Binormal, HostFormat::F32x3, (uint16_t)offsetof(HostVertex, bin), 2,
        (attribMask & VC_NBT) != 0, false);
    add(Semantic::Tangent, HostFormat::F32x3, (uint16_t)offsetof(HostVertex, tan), 3,
        (attribMask & VC_NBT) != 0, false);
    add(Semantic::Color0, HostFormat::Unorm8x4, (uint16_t)offsetof(HostVertex, col[0]), 4,
        (attribMask & VC_COL0) != 0, true);
    add(Semantic::Color1, HostFormat::Unorm8x4, (uint16_t)offsetof(HostVertex, col[1]), 5,
        (attribMask & VC_COL1) != 0, true);
    const uint16_t tex0 = (uint16_t)offsetof(HostVertex, tex[0]);
    const uint16_t texStride = (uint16_t)sizeof(((HostVertex*)nullptr)->tex[0]);
    for (int i = 0; i < 8; i++)
    {
        add(static_cast<Semantic>((int)Semantic::TexCoord0 + i), HostFormat::F32x2,
            (uint16_t)(tex0 + i * texStride), (uint8_t)(6 + i),
            (attribMask & (VC_TEX0 << i)) != 0, false);
    }
    const bool anyMtx = (attribMask & VC_POSMTX) != 0 || (attribMask & (0xFFu << 16)) != 0;
    // Matrix indices are always in the HostVertex binding; `present` reflects GX source.
    add(Semantic::MatrixIndices, HostFormat::U32x3, (uint16_t)offsetof(HostVertex, mtx), 14, anyMtx,
        false);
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
    FillHostSchema(out, attribMask);
    // Position is always required in host draws that have geometry.
    if (out.stride != sizeof(HostVertex) || out.attrCount == 0)
    {
        s_stats.fails++;
        if (error) *error = "NativeVertex: invalid HostVertex schema";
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
    // Reject empty / impossible GX descriptors (no position channel).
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
    // Shader may reference attributes; layout must provide them (or HostVertex defaults).
    // Position is always present in the host schema.
    const uint32_t need = vs.attribMask;
    // Colours / normals / tex / nbt that the shader reads must be marked present when the
    // GX VCD supplied them. Missing optional attrs are tolerated (loader zeros); mismatch
    // is reported when the shader requires an attr the layout claims absent AND the
    // shader mask includes it — we treat layout.attribMask as the sealed presence.
    const uint32_t have = layout.attribMask;
    // Soft contract: shader components should equal layout components for the sealed draw
    // (BuildVSKey uses the same VertexLoader_Components mask). Hard fail only on schema.
    if (layout.stride != sizeof(HostVertex) || layout.schemaVersion != 1)
    {
        s_stats.matchFails++;
        if (error) *error = "NativeVertex: layout schema incompatible with shader";
        return false;
    }
    if ((need & ~have) != 0)
    {
        // Allow shader to see fewer attrs than layout; disallow layout missing shader needs.
        s_stats.matchFails++;
        if (error) *error = "NativeVertex: shader attributes missing from layout";
        return false;
    }
    (void)need;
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

} // namespace NativeVertex
