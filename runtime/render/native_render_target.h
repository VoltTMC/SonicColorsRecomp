#pragma once
// A7s/A7t — Host-native render-target / attachment ownership (backend-independent).
//
// A sealed Target retains exact colour/depth AttachmentRef resources (id+generation).
 // Vulkan resolves those refs through a published attachment table — never via a
// global “active primary EFB” discovery path, g_gx, or guest memory.
#include "native_resource_lifetime.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace NativeRenderTarget
{

enum class ColorFormat : uint8_t
{
    None = 0,
    B8G8R8A8_Unorm = 1, // primary Vulkan EFB (matches swapchain blit)
    R8G8B8A8_Unorm = 2,
};

enum class DepthFormat : uint8_t
{
    None = 0,
    D32_Sfloat = 1, // primary Vulkan EFB depth
};

enum class AttachmentRole : uint8_t
{
    Color = 0,
    Depth = 1,
};

// Pipeline-compatible attachment properties (formats + samples). Not image identity.
struct Compatibility
{
    uint8_t schemaVersion = 1;
    ColorFormat colorFormat = ColorFormat::B8G8R8A8_Unorm;
    DepthFormat depthFormat = DepthFormat::D32_Sfloat;
    uint8_t sampleCount = 1;
    uint8_t hasColor = 1;
    uint8_t hasDepth = 1;
    uint8_t _pad0[2]{};

    bool operator==(const Compatibility& o) const
    {
        return schemaVersion == o.schemaVersion && colorFormat == o.colorFormat &&
               depthFormat == o.depthFormat && sampleCount == o.sampleCount &&
               hasColor == o.hasColor && hasDepth == o.hasDepth;
    }
    bool operator!=(const Compatibility& o) const { return !(*this == o); }
};

// Host attachment resource identity (opaque id + generation; no Vk*).
// A7t: `acquired` means the attachment was published into the host resource table
// and can be retained / resolved by exact (imageId, generation).
struct AttachmentRef
{
    uint64_t imageId = 0;
    uint64_t generation = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    ColorFormat colorFormat = ColorFormat::None;
    DepthFormat depthFormat = DepthFormat::None;
    AttachmentRole role = AttachmentRole::Color;
    uint8_t used = 0;
    uint8_t acquired = 0; // 1 after successful Publish / Acquire
    uint8_t _pad0[3]{};

    bool operator==(const AttachmentRef& o) const
    {
        return imageId == o.imageId && generation == o.generation && width == o.width &&
               height == o.height && colorFormat == o.colorFormat &&
               depthFormat == o.depthFormat && role == o.role && used == o.used &&
               acquired == o.acquired;
    }
    bool operator!=(const AttachmentRef& o) const { return !(*this == o); }

    NativeLifetime::Handle LifetimeHandle() const
    {
        NativeLifetime::Handle h{};
        h.kind = (role == AttachmentRole::Depth) ? NativeLifetime::Kind::DepthAttachment
                                                   : NativeLifetime::Kind::ColorAttachment;
        h.id = imageId;
        h.generation = generation;
        return h;
    }
};

// Immutable sealed render-target description — retains exact attachment resources.
struct Target
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t isPrimaryEfb = 0; // informational: game uses a single EFB; not a Vulkan lookup key
    uint8_t _pad0 = 0;
    uint64_t targetId = 0;
    uint64_t generation = 0;
    Compatibility compat{};
    AttachmentRef color{};
    AttachmentRef depth{};
    uint32_t width = 0;
    uint32_t height = 0;

    bool operator==(const Target& o) const;
    bool operator!=(const Target& o) const { return !(*this == o); }
};

constexpr uint64_t kPrimaryEfbTargetId = 1;
constexpr uint64_t kPrimaryColorImageId = 0xEFB00001ull;
constexpr uint64_t kPrimaryDepthImageId = 0xEFB00002ull;

struct Stats
{
    uint64_t publishes = 0;
    uint64_t seals = 0;
    uint64_t sealFails = 0;
    uint64_t internHits = 0;
    uint64_t internMisses = 0;
    uint64_t uniqueTargets = 0;
    uint64_t compatChecks = 0;
    uint64_t compatFails = 0;
    uint64_t replacements = 0;
    // A7t
    uint64_t attachmentsPublished = 0;
    uint64_t attachmentAcquires = 0;
    uint64_t attachmentLookups = 0;
    uint64_t attachmentLookupHits = 0;
    uint64_t attachmentLookupMisses = 0; // stale / wrong gen
    uint64_t resolveFails = 0;
};

const Stats& GetStats();
void ResetStats();

// Publish the game EFB attachment set (allocation already succeeded in the backend).
// Transactional: either both colour+depth are published or neither (on failure).
void PublishPrimary(uint32_t width, uint32_t height, uint64_t generation,
                    ColorFormat colorFmt = ColorFormat::B8G8R8A8_Unorm,
                    DepthFormat depthFmt = DepthFormat::D32_Sfloat);
void ClearPrimary();

const Target* CurrentPrimary(); // live published set (not sealed); null if none

// Seal an immutable interned copy retaining exact AttachmentRefs.
const Target* SealPrimary(std::string* error = nullptr);
bool SealTarget(const Target& in, const Target*& out, std::string* error = nullptr);
const Target* Intern(const Target& t);

bool CompatibleWithPipeline(const Target& t, const Compatibility& pipeCompat,
                            std::string* error = nullptr);

// Exact attachment resource lookup (id+generation). Does not fall back to “current primary”.
bool LookupAttachment(const AttachmentRef& want, AttachmentRef* out = nullptr,
                      std::string* error = nullptr);
bool AttachmentsLive(const Target& t, std::string* error = nullptr);

// Informational: whether `t` matches the currently published primary set.
bool MatchesPrimary(const Target& t);

uint64_t Hash(const Target& t);

} // namespace NativeRenderTarget
