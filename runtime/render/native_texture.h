#pragma once
// A7n — Host-native texture upload representation (backend-independent).
//
// GX format interpretation (tiling, TLUT, CMPR, …) belongs at the compatibility
// boundary. Vulkan receives sealed Upload descriptions pointing at host-owned
// RGBA8 (or future upload-ready) pixels — never guest VAs, GXTexFmt enums, or
// mutable g_gx texture objects.
//
// ContentIdentity is collision-safe when compared by exact fields (hash is a
// lookup accelerator only). Image GPU handles and samplers stay out of this
// header (A7c / A5q).
#include <cstdint>
#include <cstring>

namespace NativeTexture
{

enum class HostPixelFormat : uint8_t
{
    Rgba8Unorm = 0,
};

// Immutable content identity for cache / seal sharing (not a VkImage key).
struct ContentIdentity
{
    uint64_t imageKey = 0;     // boundary-derived (addr|fmt|w|h|mips|isCI bits historically)
    uint64_t contentHash = 0;  // guest RAM (+ TLUT) fingerprint from the boundary
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t levels = 1;
    uint8_t isIndexed = 0; // 1 when palette affected the decoded content
    uint8_t _pad0[3]{};

    bool operator==(const ContentIdentity& o) const
    {
        return imageKey == o.imageKey && contentHash == o.contentHash && width == o.width &&
               height == o.height && levels == o.levels && isIndexed == o.isIndexed;
    }
    bool operator!=(const ContentIdentity& o) const { return !(*this == o); }
};

struct Level
{
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t rowPitchBytes = 0; // width * 4 for Rgba8Unorm
    uint32_t _pad0 = 0;
    const uint32_t* pixels = nullptr; // host-owned; immutable after seal/finish
};

// Sealed upload-ready description. No GX types, no guest pointers, no Vk*.
struct Upload
{
    uint8_t schemaVersion = 1;
    HostPixelFormat format = HostPixelFormat::Rgba8Unorm;
    uint8_t _pad0[2]{};
    uint32_t levels = 1;
    ContentIdentity id{};
    Level level[16]{};

    bool operator==(const Upload& o) const;
    bool operator!=(const Upload& o) const { return !(*this == o); }
};

struct Stats
{
    uint64_t decodes = 0;
    uint64_t decodeLevels = 0;
    uint64_t decodeFails = 0;
    uint64_t validates = 0;
    uint64_t validateFails = 0;
};

const Stats& GetStats();
void ResetStats();

// Mix for unordered_map lookup (accelerator only — always confirm with ==).
uint64_t MixContentId(uint64_t imageKey, uint64_t contentHash);

bool Validate(const Upload& u);

// Build Level metadata for RGBA8 tightly packed rows (rowPitch = width * 4).
Level MakeRgba8Level(uint32_t w, uint32_t h, const uint32_t* pixels);

// Boundary helper: decode one GX-encoded level into host RGBA8 (R in byte 0).
// `gxFmt` / `tlutFmt` are GX numeric encodings consumed only at the boundary;
// Vulkan must not call this. Returns false on null dst/src or zero dimensions.
bool DecodeLevelRgba8(uint32_t* dst, const uint8_t* src, uint32_t w, uint32_t h, uint32_t gxFmt,
                      const uint8_t* tlut, uint32_t tlutFmt);

} // namespace NativeTexture
