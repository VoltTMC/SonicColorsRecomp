#include "native_pipeline.h"

#include "../gx/gfx_draw.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace NativePipeline
{
namespace
{
Stats s_stats{};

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

struct Bucket
{
    std::vector<std::unique_ptr<Description>> entries;
};
std::unordered_map<uint64_t, Bucket> s_intern;

// GX src-factor table → host colour factor (hasDestAlpha resolves DstAlpha slots).
BlendFactor LowerGxSrcFactor(uint8_t gx, bool hasDestAlpha)
{
    switch (gx & 7)
    {
    case 0: return BlendFactor::Zero;
    case 1: return BlendFactor::One;
    case 2: return BlendFactor::DstColor;
    case 3: return BlendFactor::OneMinusDstColor;
    case 4: return BlendFactor::SrcAlpha;
    case 5: return BlendFactor::OneMinusSrcAlpha;
    case 6: return hasDestAlpha ? BlendFactor::DstAlpha : BlendFactor::One;
    default: return hasDestAlpha ? BlendFactor::OneMinusDstAlpha : BlendFactor::Zero;
    }
}

// GX dst-factor table → host colour factor.
BlendFactor LowerGxDstFactor(uint8_t gx, bool hasDestAlpha)
{
    switch (gx & 7)
    {
    case 0: return BlendFactor::Zero;
    case 1: return BlendFactor::One;
    case 2: return BlendFactor::SrcColor;
    case 3: return BlendFactor::OneMinusSrcColor;
    case 4: return BlendFactor::SrcAlpha;
    case 5: return BlendFactor::OneMinusSrcAlpha;
    case 6: return hasDestAlpha ? BlendFactor::DstAlpha : BlendFactor::One;
    default: return hasDestAlpha ? BlendFactor::OneMinusDstAlpha : BlendFactor::Zero;
    }
}

// Colour factor → corresponding alpha factor (pre-A88 Vulkan GxBlendToAlphaFactor).
BlendFactor ColorFactorToAlpha(BlendFactor c)
{
    switch (c)
    {
    case BlendFactor::SrcColor: return BlendFactor::SrcAlpha;
    case BlendFactor::OneMinusSrcColor: return BlendFactor::OneMinusSrcAlpha;
    case BlendFactor::DstColor: return BlendFactor::DstAlpha;
    case BlendFactor::OneMinusDstColor: return BlendFactor::OneMinusDstAlpha;
    default: return c;
    }
}
} // namespace

bool Description::operator==(const Description& o) const
{
    if (schemaVersion != o.schemaVersion || topology != o.topology || cull != o.cull ||
        frontFaceClockwise != o.frontFaceClockwise || depthTest != o.depthTest ||
        depthWrite != o.depthWrite || depthCompare != o.depthCompare || blendEnable != o.blendEnable ||
        blendSubtract != o.blendSubtract || srcColorFactor != o.srcColorFactor ||
        dstColorFactor != o.dstColorFactor || srcAlphaFactor != o.srcAlphaFactor ||
        dstAlphaFactor != o.dstAlphaFactor || colorBlendOp != o.colorBlendOp ||
        alphaBlendOp != o.alphaBlendOp || logicOpEnable != o.logicOpEnable || logicOp != o.logicOp ||
        colorWriteMask != o.colorWriteMask || hasDestAlpha != o.hasDestAlpha ||
        sampleCount != o.sampleCount || colorFormat != o.colorFormat || depthFormat != o.depthFormat ||
        vsKeyHash != o.vsKeyHash || psKeyHash != o.psKeyHash || layoutHash != o.layoutHash ||
        shaderHash != o.shaderHash)
        return false;
    if (shader != o.shader)
    {
        if (!shader || !o.shader) return false;
        if (*shader != *o.shader) return false;
    }
    if (layout != o.layout)
    {
        if (!layout || !o.layout) return false;
        if (*layout != *o.layout) return false;
    }
    return true;
}

const Stats& GetStats() { return s_stats; }

void ResetStats() { s_stats = {}; }

void DecodeBlendMode(uint16_t blendMode, uint8_t& enable, uint8_t& subtract, uint8_t& src, uint8_t& dst)
{
    enable = (blendMode & 1) ? 1 : 0;
    subtract = ((blendMode >> 11) & 1) ? 1 : 0;
    dst = (uint8_t)((blendMode >> 5) & 7);
    src = (uint8_t)((blendMode >> 8) & 7);
}

CompareOp FromGxDepthCompare(uint8_t gxCmp) { return static_cast<CompareOp>(gxCmp & 7); }

CullMode FromGxCullBits(uint32_t gxCull)
{
    // GEN_MODE bits 14..15: 1 = cull back, 2 = cull front (CW fronts).
    // 3 = cull all → Flush early-outs; treat as None if it ever reaches seal.
    if (gxCull == 1) return CullMode::Back;
    if (gxCull == 2) return CullMode::Front;
    return CullMode::None;
}

CullMode FromGfxCull(uint8_t gfxCull)
{
    // GfxCull already uses host face names (Front=cull front, Back=cull back).
    if (gfxCull == 1) return CullMode::Front;
    if (gfxCull == 2) return CullMode::Back;
    return CullMode::None;
}

uint8_t LowerColorWriteMask(uint16_t cmode0, bool hasDestAlpha)
{
    uint8_t mask = 0;
    if ((cmode0 >> 3) & 1) mask |= 0x7; // RGB
    if (((cmode0 >> 4) & 1) && hasDestAlpha) mask |= 0x8; // A only for RGBA6
    return mask;
}

void LowerBlendState(uint16_t cmode0, bool hasDestAlpha, Description& out)
{
    uint8_t en = 0, sub = 0, src = 0, dst = 0;
    DecodeBlendMode(cmode0, en, sub, src, dst);
    out.blendEnable = en;
    out.blendSubtract = sub;
    out.hasDestAlpha = hasDestAlpha ? 1 : 0;
    out.srcColorFactor = LowerGxSrcFactor(src, hasDestAlpha);
    out.dstColorFactor = LowerGxDstFactor(dst, hasDestAlpha);
    out.srcAlphaFactor = ColorFactorToAlpha(out.srcColorFactor);
    out.dstAlphaFactor = ColorFactorToAlpha(out.dstColorFactor);
    out.colorBlendOp = sub ? BlendOp::ReverseSubtract : BlendOp::Add;
    out.alphaBlendOp = out.colorBlendOp;
    // GX CMODE0: bit1 = logic enable, bits12..15 = logic op.
    out.logicOpEnable = ((cmode0 >> 1) & 1) ? 1 : 0;
    out.logicOp = static_cast<LogicOp>((cmode0 >> 12) & 0xF);
}

uint64_t Hash(const Description& d)
{
    // Lookup accelerator only. Interned shader/layout pointers are stable identities.
    return Fnv1a64(&d, sizeof(d));
}

const Description* Intern(const Description& d)
{
    const uint64_t h = Hash(d);
    Bucket& b = s_intern[h];
    for (auto& e : b.entries)
    {
        if (*e == d)
        {
            s_stats.internHits++;
            return e.get();
        }
        s_stats.collisions++;
    }
    s_stats.internMisses++;
    auto owned = std::make_unique<Description>(d);
    const Description* p = owned.get();
    b.entries.push_back(std::move(owned));
    s_stats.uniqueDescriptions = 0;
    for (auto& kv : s_intern)
        s_stats.uniqueDescriptions += kv.second.entries.size();
    return p;
}

bool FromSealedBatch(const GfxDrawBatch& batch, uint64_t vsKeyHash, uint64_t psKeyHash, Description& out,
                     std::string* error)
{
    std::memset(&out, 0, sizeof(out));
    out.schemaVersion = 3;

    if (batch.nativeDraw)
        out.topology = batch.nativeDraw->topology;
    else
        out.topology = NativeDraw::TopologyFromUint8((uint8_t)batch.topo);

    // A89: explicit GfxCull → host CullMode (Flush already applied GfxCullFromGx).
    out.cull = FromGfxCull(static_cast<uint8_t>(batch.cull));
    out.frontFaceClockwise = 1;
    out.depthTest = batch.depthTest ? 1 : 0;
    out.depthWrite = batch.depthWrite ? 1 : 0;
    if (batch.depthCompare > 7)
    {
        s_stats.fails++;
        if (error) *error = "NativePipeline: depthCompare out of range";
        return false;
    }
    out.depthCompare = FromGxDepthCompare(batch.depthCompare);

    const bool hasDestAlpha = batch.pixelFormat == 1;
    // Prefer sealed colour-write mask from the batch (already lowered at Flush).
    // Re-derive blend/logic from CMODE0 word on the batch.
    LowerBlendState(batch.blendMode, hasDestAlpha, out);
    out.colorWriteMask = batch.colorWriteMask & 0xF;
    out.sampleCount = 1;
    // A7s: colour/depth formats from published primary EFB (or defaults).
    if (const NativeRenderTarget::Target* rt = NativeRenderTarget::CurrentPrimary())
    {
        out.colorFormat = rt->compat.colorFormat;
        out.depthFormat = rt->compat.depthFormat;
        out.sampleCount = rt->compat.sampleCount ? rt->compat.sampleCount : 1;
    }
    else
    {
        out.colorFormat = NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm;
        out.depthFormat = NativeRenderTarget::DepthFormat::D32_Sfloat;
    }

    out.vsKeyHash = vsKeyHash;
    out.psKeyHash = psKeyHash;
    out.layout = batch.nativeVertexLayout;
    out.layoutHash = out.layout ? NativeVertex::Hash(*out.layout) : 0;
    out.shader = batch.nativeShader;
    out.shaderHash = out.shader ? NativeShader::Hash(*out.shader) : 0;

    if (!out.layout)
    {
        s_stats.fails++;
        if (error) *error = "NativePipeline: missing vertex layout";
        return false;
    }
    if (out.schemaVersion != 3)
    {
        s_stats.fails++;
        if (error) *error = "NativePipeline: bad schema";
        return false;
    }
    s_stats.translations++;
    return true;
}

} // namespace NativePipeline
