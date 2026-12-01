#include "native_pipeline.h"

#include "../gx/gfx_draw.h"

#include <memory>
#include <unordered_map>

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
} // namespace

bool Description::operator==(const Description& o) const
{
    if (schemaVersion != o.schemaVersion || topology != o.topology || cull != o.cull ||
        frontFaceClockwise != o.frontFaceClockwise || depthTest != o.depthTest ||
        depthWrite != o.depthWrite || depthCompare != o.depthCompare || blendEnable != o.blendEnable ||
        blendSubtract != o.blendSubtract || blendSrcFactor != o.blendSrcFactor ||
        blendDstFactor != o.blendDstFactor || colorBlendOp != o.colorBlendOp ||
        alphaBlendOp != o.alphaBlendOp || colorWriteMask != o.colorWriteMask ||
        hasDestAlpha != o.hasDestAlpha || sampleCount != o.sampleCount || colorFormat != o.colorFormat ||
        depthFormat != o.depthFormat || vsKeyHash != o.vsKeyHash || psKeyHash != o.psKeyHash ||
        layoutHash != o.layoutHash || shaderHash != o.shaderHash)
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
    out.schemaVersion = 1;

    if (batch.nativeDraw)
        out.topology = batch.nativeDraw->topology;
    else
        out.topology = NativeDraw::TopologyFromUint8((uint8_t)batch.topo);

    out.cull = static_cast<CullMode>(batch.cull);
    out.frontFaceClockwise = 1;
    out.depthTest = batch.depthTest ? 1 : 0;
    out.depthWrite = batch.depthWrite ? 1 : 0;
    if (batch.depthCompare > 7)
    {
        s_stats.fails++;
        if (error) *error = "NativePipeline: depthCompare out of range";
        return false;
    }
    out.depthCompare = static_cast<CompareOp>(batch.depthCompare);

    uint8_t en = 0, sub = 0, src = 0, dst = 0;
    DecodeBlendMode(batch.blendMode, en, sub, src, dst);
    out.blendEnable = en;
    out.blendSubtract = sub;
    out.blendSrcFactor = src;
    out.blendDstFactor = dst;
    out.colorBlendOp = sub ? BlendOp::ReverseSubtract : BlendOp::Add;
    out.alphaBlendOp = out.colorBlendOp;
    out.colorWriteMask = batch.colorWriteMask & 0xF;
    out.hasDestAlpha = (batch.pixelFormat == 1) ? 1 : 0;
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
    if (out.schemaVersion != 1)
    {
        s_stats.fails++;
        if (error) *error = "NativePipeline: bad schema";
        return false;
    }
    s_stats.translations++;
    return true;
}

} // namespace NativePipeline
