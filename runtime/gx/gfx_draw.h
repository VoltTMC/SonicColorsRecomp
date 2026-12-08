#pragma once
// A7a host-native draw contract (built by GX compatibility Flush; consumed by Vulkan).
// Names retain GX heritage (TEV keys, blendMode packing) but the *ownership* model is
// host-side: see native_render.h. Vulkan must not read g_gx during VkGx_Draw.
// A4e: carries full VSKey/PSKey TEV IR + multi-texture binds (not Stage-B tex0-only).
#include "shadergen.h"
#include "vertex_loader.h"
#include "../render/native_draw.h"
#include "../render/native_pipeline.h"
#include "../render/native_shader_ir.h"
#include "../render/native_shader_parameters.h"
#include "../render/native_vertex_layout.h"

#include <cstdint>

enum class GfxTopo : uint8_t
{
    TriList = 0,
    LineList = 1,
    PointList = 2,
};

enum class GfxCull : uint8_t
{
    None = 0,
    Front = 1,
    Back = 2,
};

// GX GEN_MODE cull (bits 14..15): 0=none, 1=cull back, 2=cull front, 3=all.
// Map to GfxCull for backends. D3D11 and Vulkan both treat GX fronts as clockwise
// in screen space (D3D FrontCounterClockwise=FALSE / VK_FRONT_FACE_CLOCKWISE).
// Do not invert cull or front-face to "compensate" for GLSL clip.y = -clip.y —
// that made cull-back discard intended fronts (A4j TR1 sky/background).
inline GfxCull GfxCullFromGx(uint32_t gxCull)
{
    if (gxCull == 1) return GfxCull::Back;
    if (gxCull == 2) return GfxCull::Front;
    return GfxCull::None;
}

// Vulkan / D3D cull bit to apply for a GfxCull value when front faces are CW.
// 0=none, 1=cull front faces, 2=cull back faces (matches D3D11_CULL_* numbering).
inline uint8_t GfxCullHwMode(GfxCull c)
{
    if (c == GfxCull::Back) return 2;  // cull back
    if (c == GfxCull::Front) return 1; // cull front
    return 0;
}

struct GfxViewport
{
    float x = 0, y = 0, w = 0, h = 0;
    float minDepth = 0, maxDepth = 1;
};

struct GfxScissor
{
    int32_t x = 0, y = 0, w = 0, h = 0;
};

namespace NativeTexture
{
struct Upload;
}

// CPU-side texture bind. After NativeRender_SealDrawBatch (A7c/A7n): rgba/mips point at
// shared host pixel cache (or null for EFB / VkGx cache-hit identity); sampler fields
// are value snapshots (immutable for the sealed draw). nativeUpload is the A7n sealed
// host-native upload description when pixels were decoded/owned. Vulkan owns VkImage/VkSampler.
struct GfxTexBind
{
    const uint32_t* rgba = nullptr; // nullptr → unbound / white / identity-only / EFB
    uint32_t w = 1, h = 1;
    uint64_t key = 0;               // cache key (addr|fmt|w|h|isCI) — matches D3D identity
    uint64_t contentHash = 0;       // A5q: guest RAM (+ TLUT for CI) hash; required for cache hit
    bool use = false;
    // Sealed sampler description (from GX TEX_MODE0 at flush). Distinct from image identity.
    uint8_t wrapU = 0, wrapV = 0;   // 0=clamp, 1=repeat, 2=mirror, 3=repeat
    uint8_t magLinear = 0, minLinear = 0;
    uint32_t levels = 1;
    const uint32_t* mipRgba[16]{}; // level 0..levels-1 RGBA8
    uint32_t mipW[16]{}, mipH[16]{};
    uint32_t efbCopyAddr = 0; // non-zero → UploadTex uses VkGx EFB-copy cache (rgba optional)
    uint8_t mipFilter = 0;    // 0=nearest-mip, 1=linear-mip when levels>1
    float minLod = 0, maxLod = 0;
    // A7n: sealed upload description (host RGBA8 levels). Null for EFB / identity-only /
    // unbound. Vulkan prefers this over reconstructing from GX state.
    const NativeTexture::Upload* nativeUpload = nullptr;
};

struct GfxDrawBatch
{
    GfxTopo topo = GfxTopo::TriList;
    GfxCull cull = GfxCull::None;
    GfxViewport viewport{};
    GfxScissor scissor{};

    // After NativeRender_SealDrawBatch (A7b/A7h/A7i):
    //   Vulkan A7i pre-seal: packed bytes already in pending A7b slot; vertStride == layout->stride.
    //   Legacy/tests pre-seal: HostVertex*; SealGeom packs (A7h).
    //   Post-seal: packed bytes in sealed geom slot; vertStride == layout->stride.
    const void* verts = nullptr;
    uint32_t vertCount = 0;
    uint32_t vertStride = 0; // bytes per vertex (0 ⇒ treat as sizeof(HostVertex) until seal)
    const uint32_t* indices = nullptr; // host U32 indices (GX prims expanded at boundary)
    uint32_t indexCount = 0;
    // A7g/A7h: interned packed host-native vertex layout. Vulkan must not read VCD/VAT.
    const NativeVertex::Layout* nativeVertexLayout = nullptr;
    // A7j: sealed host-native draw command (topology + index/vertex ranges). Null until seal.
    const NativeDraw::Command* nativeDraw = nullptr;
    // A7k: sealed host-native graphics pipeline identity. Null until seal.
    const NativePipeline::Description* nativePipeline = nullptr;

    // After NativeRender_SealDrawBatch (A7a): host XF snapshot (never g_gx.xfmem).
    // A86: Flush binds NativeTransform::FloatMem(); Seal copies into a sealed slot
    // before Vulkan records. Legacy SCR_A86_NATIVE_TRANSFORM=0 may bind g_gx.xfmem
    // only until seal.
    const float* xfmem = nullptr;
    uint32_t xfFloatCount = 0x680; // A4n: match D3D SSBO/SRV size (matrices/lights); xfregs are separate
    bool xfDirty = true;
    // Inclusive/exclusive float indices into xfmem for partial uploads (0/0 ⇒ full xfFloatCount).
    uint32_t xfDirtyBegin = 0;
    uint32_t xfDirtyEnd = 0;
    // A5n: monotonic XF mutation generation (bumped in MarkXfDirtyRange). Slot records the
    // generation it actually uploaded; equality alone is not used as a byte-equality proof
    // when dirty-range metadata is absent (0/0 ⇒ full hash/memcmp fallback).
    uint64_t xfGeneration = 0;

    // A7d: after SealDrawBatch, keys match a host shader-identity entry; vs/ps and
    // blend/depth/cull/viewport are per-draw host snapshots (independent of live BP/TEV).
    // A7o: shaderParams is the Vulkan-facing parameter snapshot (from vs/ps at seal).
    VSConstants vs{};
    PSConstants ps{};
    // A90: canonical sealed shader/material semantics (authoritative for SealMaterial).
    NativeShader::MaterialSnapshot materialSnap{};
    // Legacy GX-shaped keys — derived from materialSnap for diagnostic packet fields only.
    VSKey vsKey{};
    PSKey psKey{};
    bool hasShaderKeys = false;
    bool hasShaderParams = false;
    NativeShader::Parameters shaderParams{};
    // A128: bumped when shaderParams content is newly derived; copied on slot reuse.
    uint64_t paramGeneration = 0;
    // A7f/A90: host-native shader IR (interned). Null until SealMaterial / FromMaterialSnapshot.
    const NativeShader::Program* nativeShader = nullptr;

    // Up to 8 GX texture maps. Stages select maps via PSKey tevOrder.
    GfxTexBind tex[8]{};
    uint32_t usedMaps = 0; // bitmask of maps referenced by TEV / ind stages

    // A91: typed pipeline semantics (authoritative for SealPipeline / FromSealedBatch).
    NativePipeline::StateSnapshot pipelineSnap{};

    bool depthTest = true;
    bool depthWrite = true;
    uint8_t depthCompare = 3; // legacy GX Z bits (diagnostic); prefer pipelineSnap
    bool blendEnable = false;
    // Legacy CMODE0 word / write mask — diagnostic; prefer pipelineSnap.
    uint16_t blendMode = 0;   // BP(0x41) & 0xFFFF
    uint8_t colorWriteMask = 0xF; // RGBA bits; 0 = no color update
    uint8_t pixelFormat = 0;  // GX pixel format (1 = RGBA6 has dest alpha)

    // A167: FlushVulkan sets when not A160 tex-partial (A162 also required sticky prep).
    // NativeRender_SubmitDraw then thin-patches LastDrawPacket when gens/keys match.
    bool thinFlushCandidate = false;
    // A167: BP/tex generations at Flush — thin reuses sealed mat/pipe/tex only when these
    // match the last successful SubmitDraw (shader keys alone omit blend/Z pipe changes).
    uint64_t thinMatGen = 0;
    uint64_t thinPipeGen = 0;
    uint64_t thinTexGen = 0;
};

// A4f / A7e: EFB → texture copy (host values). destAddr is an opaque cache key derived
// at the compatibility boundary (historically guest EA bits) — not a VA for Vulkan to
// dereference. Prefer hasRamFingerprint + ramHash/ramSize sealed at the boundary.
struct GfxEfbCopyRequest
{
    int sx = 0, sy = 0, sw = 0, sh = 0; // native GX pixels
    uint32_t destAddr = 0;              // opaque EfbCopyKey (not a guest VA for VkGx)
    uint32_t fmt = 0;                   // GX copy texture format (ctl-derived)
    bool intensity = false;
    bool depthSrc = false;
    bool half = false; // 2×2 box filter / half resolution
    uint32_t gxFrame = ~0u; // renderer s_frame at copy time (RAM fingerprint freshness)
    uint64_t ramHash = 0;
    uint32_t ramSize = 0;
    bool hasRamFingerprint = false;
};
