#pragma once
// A7e/A7u — Host-native clear / EFB / XFB operation requests (backend-independent).
//
// Sealed at the GX compatibility boundary. The Vulkan backend consumes these
// value types only — never guest VAs, FIFO bytes, or mutable g_gx.
#include "native_render_target.h"

#include <cstdint>

struct NativeClearRequest
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0; // GX pixel rect (inclusive-exclusive)
    float color[4]{0, 0, 0, 1};         // RGBA
    float depth = 1.0f;
    bool clearColor = false;
    bool clearDepth = false;
    // Stencil clear is unused by current GX PE path; reserved for completeness.
    bool clearStencil = false;
    uint32_t stencil = 0;
    // A7s: sealed attachments being cleared (required after SealClear).
    const NativeRenderTarget::Target* target = nullptr;
};

// Opaque destKey: host cache identity derived at the compatibility boundary
// (historically guest EA bits). Vulkan must not treat it as a dereferenceable VA.
struct NativeEfbCopyRequest
{
    int sx = 0, sy = 0, sw = 0, sh = 0;
    uint32_t destKey = 0;
    uint32_t fmt = 0;
    bool intensity = false;
    bool depthSrc = false;
    bool half = false;
    uint32_t gxFrame = ~0u;
    // Fingerprint of guest dest RAM captured at the boundary (optional but preferred).
    uint64_t ramHash = 0;
    uint32_t ramSize = 0;
    bool hasRamFingerprint = false;
    // A7s: sealed source EFB target (required after SealEfbCopy). Dest remains destKey.
    const NativeRenderTarget::Target* sourceTarget = nullptr;
};

// A7m: host-native EFB-copy cache lookup identity. Guest RAM is fingerprinted at the
// GX compatibility boundary; Vulkan compares sealed values only (never PhysPtr).
struct NativeEfbCopyLookup
{
    uint32_t destKey = 0;       // opaque cache key (historically guest EA bits)
    uint32_t gxFrame = ~0u;     // ~0u ⇒ skip freshness (post-decision bind path)
    uint64_t ramHash = 0;       // current dest-RAM fingerprint (boundary)
    uint32_t ramSize = 0;       // bytes covered by ramHash
    bool hasRamFingerprint = false;
};

// Cross-frame freshness: same-frame always hits; cross-frame requires matching sealed
// fingerprint. entrySize==0 means the cache entry has no stored fingerprint → miss.
inline bool NativeEfb_FreshnessHit(const NativeEfbCopyLookup& look, uint32_t entryHashedFrame,
                                   uint64_t entryRamHash, uint32_t entryRamSize)
{
    if (look.gxFrame == ~0u) return true;
    if (look.gxFrame == entryHashedFrame) return true;
    if (entryRamSize == 0) return false;
    if (!look.hasRamFingerprint || look.ramSize != entryRamSize) return false;
    return look.ramHash == entryRamHash;
}

// XFB presentation: blit host EFB region → swapchain. Guest VI/XFB timing stays above.
struct NativeXfbPresentRequest
{
    int sx = 0, sy = 0, sw = 0, sh = 0; // EFB source rect in GX pixels
};
