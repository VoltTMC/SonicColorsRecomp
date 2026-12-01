#pragma once
// A7s — Host-native render-target / attachment description (backend-independent).
//
// Captures colour + depth identity, formats, dimensions and pipeline compatibility.
// No Vk* handles, no GX registers, no guest VAs, no mutable g_gx. Vulkan resolves
// attachment resources from sealed Target identity — never from active GX/EFB globals.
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
struct AttachmentRef
{
    uint64_t imageId = 0;
    uint64_t generation = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    ColorFormat colorFormat = ColorFormat::None;
    DepthFormat depthFormat = DepthFormat::None;
    uint8_t used = 0;
    uint8_t _pad0[5]{};

    bool operator==(const AttachmentRef& o) const
    {
        return imageId == o.imageId && generation == o.generation && width == o.width &&
               height == o.height && colorFormat == o.colorFormat &&
               depthFormat == o.depthFormat && used == o.used;
    }
    bool operator!=(const AttachmentRef& o) const { return !(*this == o); }
};

// Immutable sealed render-target description.
struct Target
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0;
    uint8_t isPrimaryEfb = 0;
    uint8_t _pad0 = 0;
    uint64_t targetId = 0;   // stable set identity (kPrimaryEfbTargetId for EFB)
    uint64_t generation = 0; // bumped on replace / resize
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
};

const Stats& GetStats();
void ResetStats();

// Vulkan (or tests) publishes the live primary EFB when created / resized.
void PublishPrimary(uint32_t width, uint32_t height, uint64_t generation,
                    ColorFormat colorFmt = ColorFormat::B8G8R8A8_Unorm,
                    DepthFormat depthFmt = DepthFormat::D32_Sfloat);
void ClearPrimary();

// Current published primary (null before first Publish / after Clear). Not sealed.
const Target* CurrentPrimary();

// Seal an immutable interned copy of the current primary (or a default EFB for tests).
const Target* SealPrimary(std::string* error = nullptr);

// Build + intern an arbitrary sealed target (tests / future multi-target).
bool SealTarget(const Target& in, const Target*& out, std::string* error = nullptr);
const Target* Intern(const Target& t);

bool CompatibleWithPipeline(const Target& t, const Compatibility& pipeCompat, std::string* error = nullptr);
bool MatchesPrimary(const Target& t);

uint64_t Hash(const Target& t);

} // namespace NativeRenderTarget
