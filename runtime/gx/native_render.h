#pragma once
// A7a/A7b — Host-native rendering contract at the GX→Vulkan boundary.
//
// Contract object: GfxDrawBatch (see gfx_draw.h).
// Compatibility front-end (FIFO / state / FlushVulkan) translates guest GX into a
// sealed GfxDrawBatch. Vulkan (VkGx_*) consumes only that batch — never GX FIFO
// bytes, never PPC structures, and never mutable g_gx during draw recording.
//
// Ownership after NativeRender_SealDrawBatch / SubmitDraw:
//   - verts / indices (A7b): host-owned ping-pong snapshot arenas in NativeRender.
//     Immutable for the lease of that slot. Sync SubmitDraw copies into Vulkan rings
//     before return; Vulkan must not retain sealed pointers after SubmitDraw returns.
//     Slot may be reused on a later seal (N+2 with 2-slot ping-pong).
//   - tex[].rgba / mipRgba: owned by FlushVulkan decode scratch (or EFB-copy
//     cache via efbCopyAddr); Vulkan UploadTex copies before return.
//   - xfmem (A7a): host-owned snapshot in NativeRender; Vulkan must not read
//     g_gx.xfmem.
//   - vs / ps / vsKey / psKey: value members of the batch (host-owned).
//
// Frame ops that are not draws (clear / XFB present) use VkGx_* directly today;
// Sync submission / fences / queue behaviour are unchanged by A7b.
#include "gfx_draw.h"

#include <cstdint>
#include <string>

struct NativeRenderStats
{
    uint64_t drawsSubmitted = 0;
    uint64_t xfSeals = 0;          // times XF was copied into the host snapshot
    uint64_t xfSealBytes = 0;
    uint64_t xfAlreadySealed = 0;  // batch.xfmem already pointed at snapshot
    uint64_t drawFails = 0;

    // A7b geometry seal
    uint64_t geomSeals = 0;         // successful vert+index seal operations
    uint64_t vertSealBytes = 0;
    uint64_t indexSealBytes = 0;
    uint64_t geomAlreadySealed = 0;
    uint64_t geomSealFails = 0;     // overflow / null / alloc — draw not submitted with live source
    uint64_t geomEmpty = 0;         // indexCount==0 short-circuit
};

const NativeRenderStats& NativeRender_Stats();
void NativeRender_ResetStats();

// Snapshot XF + vertex/index into host storage and retarget batch pointers.
// Always enabled (no opt-in flag). Geom seal failures leave verts/indices cleared.
bool NativeRender_SealDrawBatch(GfxDrawBatch& batch);

// True if batch.xfmem points at the NativeRender XF snapshot arena.
bool NativeRender_XfIsSealed(const GfxDrawBatch& batch);

// True if batch.verts/indices point at a NativeRender geom snapshot slot (or empty sealed).
bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch);

// SealDrawBatch + VkGx_Draw. Vulkan flush path. Fails if geom seal fails.
bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error);
