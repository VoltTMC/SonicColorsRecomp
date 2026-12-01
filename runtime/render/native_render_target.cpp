#include "native_render_target.h"

#include <memory>
#include <unordered_map>
#include <vector>

namespace NativeRenderTarget
{
namespace
{
Stats s_stats{};
Target s_primary{};
bool s_primaryLive = false;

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
    std::vector<std::unique_ptr<Target>> entries;
};
std::unordered_map<uint64_t, Bucket> s_intern;

void FillPrimaryBody(Target& t, uint32_t width, uint32_t height, uint64_t generation,
                     ColorFormat colorFmt, DepthFormat depthFmt)
{
    t = {};
    t.schemaVersion = 1;
    t.isPrimaryEfb = 1;
    t.targetId = kPrimaryEfbTargetId;
    t.generation = generation ? generation : 1;
    t.width = width;
    t.height = height;
    t.compat.schemaVersion = 1;
    t.compat.colorFormat = colorFmt;
    t.compat.depthFormat = depthFmt;
    t.compat.sampleCount = 1;
    t.compat.hasColor = 1;
    t.compat.hasDepth = 1;

    t.color.used = 1;
    t.color.imageId = kPrimaryColorImageId;
    t.color.generation = t.generation;
    t.color.width = width;
    t.color.height = height;
    t.color.colorFormat = colorFmt;

    t.depth.used = 1;
    t.depth.imageId = kPrimaryDepthImageId;
    t.depth.generation = t.generation;
    t.depth.width = width;
    t.depth.height = height;
    t.depth.depthFormat = depthFmt;
}

bool ValidateTarget(const Target& t, std::string* error)
{
    if (t.schemaVersion != 1)
    {
        if (error) *error = "NativeRenderTarget: bad schema";
        return false;
    }
    if (!t.targetId)
    {
        if (error) *error = "NativeRenderTarget: missing targetId";
        return false;
    }
    if (!t.width || !t.height)
    {
        if (error) *error = "NativeRenderTarget: zero dimensions";
        return false;
    }
    if (t.compat.sampleCount == 0)
    {
        if (error) *error = "NativeRenderTarget: sampleCount 0";
        return false;
    }
    if (t.compat.hasColor)
    {
        if (!t.color.used || t.color.colorFormat == ColorFormat::None)
        {
            if (error) *error = "NativeRenderTarget: colour attachment incomplete";
            return false;
        }
        if (t.color.width != t.width || t.color.height != t.height)
        {
            if (error) *error = "NativeRenderTarget: colour size mismatch";
            return false;
        }
    }
    if (t.compat.hasDepth)
    {
        if (!t.depth.used || t.depth.depthFormat == DepthFormat::None)
        {
            if (error) *error = "NativeRenderTarget: depth attachment incomplete";
            return false;
        }
        if (t.depth.width != t.width || t.depth.height != t.height)
        {
            if (error) *error = "NativeRenderTarget: depth size mismatch";
            return false;
        }
    }
    if (!t.compat.hasColor && !t.compat.hasDepth)
    {
        if (error) *error = "NativeRenderTarget: no attachments";
        return false;
    }
    return true;
}
} // namespace

bool Target::operator==(const Target& o) const
{
    return schemaVersion == o.schemaVersion && sealed == o.sealed && isPrimaryEfb == o.isPrimaryEfb &&
           targetId == o.targetId && generation == o.generation && compat == o.compat &&
           color == o.color && depth == o.depth && width == o.width && height == o.height;
}

const Stats& GetStats() { return s_stats; }

void ResetStats() { s_stats = {}; }

void PublishPrimary(uint32_t width, uint32_t height, uint64_t generation, ColorFormat colorFmt,
                    DepthFormat depthFmt)
{
    if (s_primaryLive && (s_primary.width != width || s_primary.height != height ||
                          s_primary.generation != generation))
        s_stats.replacements++;
    FillPrimaryBody(s_primary, width, height, generation, colorFmt, depthFmt);
    s_primaryLive = true;
    s_stats.publishes++;
}

void ClearPrimary()
{
    s_primary = {};
    s_primaryLive = false;
}

const Target* CurrentPrimary() { return s_primaryLive ? &s_primary : nullptr; }

uint64_t Hash(const Target& t) { return Fnv1a64(&t, sizeof(t)); }

const Target* Intern(const Target& t)
{
    Target key = t;
    key.sealed = 1; // interned targets are always sealed; hash/eq use sealed=1
    const uint64_t h = Hash(key);
    Bucket& b = s_intern[h];
    for (auto& e : b.entries)
    {
        if (*e == key)
        {
            s_stats.internHits++;
            return e.get();
        }
    }
    s_stats.internMisses++;
    auto owned = std::make_unique<Target>(key);
    const Target* p = owned.get();
    b.entries.push_back(std::move(owned));
    s_stats.uniqueTargets = 0;
    for (auto& kv : s_intern)
        s_stats.uniqueTargets += kv.second.entries.size();
    return p;
}

const Target* SealPrimary(std::string* error)
{
    Target body{};
    if (s_primaryLive)
        body = s_primary;
    else
    {
        // Unit tests / inactive backend: default GX EFB size, generation 1.
        FillPrimaryBody(body, 640, 528, 1, ColorFormat::B8G8R8A8_Unorm, DepthFormat::D32_Sfloat);
    }
    body.sealed = 1;
    if (!ValidateTarget(body, error))
    {
        s_stats.sealFails++;
        return nullptr;
    }
    const Target* p = Intern(body);
    s_stats.seals++;
    return p;
}

bool SealTarget(const Target& in, const Target*& out, std::string* error)
{
    out = nullptr;
    Target body = in;
    body.sealed = 1;
    if (!ValidateTarget(body, error))
    {
        s_stats.sealFails++;
        return false;
    }
    out = Intern(body);
    s_stats.seals++;
    return true;
}

bool CompatibleWithPipeline(const Target& t, const Compatibility& pipeCompat, std::string* error)
{
    s_stats.compatChecks++;
    if (!t.sealed || t.schemaVersion != 1)
    {
        s_stats.compatFails++;
        if (error) *error = "NativeRenderTarget: unsealed target";
        return false;
    }
    if (t.compat != pipeCompat)
    {
        s_stats.compatFails++;
        if (error) *error = "NativeRenderTarget: pipeline attachment mismatch";
        return false;
    }
    return true;
}

bool MatchesPrimary(const Target& t)
{
    if (!s_primaryLive) return t.isPrimaryEfb && t.targetId == kPrimaryEfbTargetId;
    return t.targetId == s_primary.targetId && t.generation == s_primary.generation &&
           t.width == s_primary.width && t.height == s_primary.height &&
           t.compat == s_primary.compat;
}

} // namespace NativeRenderTarget
