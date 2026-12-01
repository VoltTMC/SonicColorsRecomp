#pragma once
// A7a — Host-native rendering contract at the GX→Vulkan boundary.
//
// Contract object: GfxDrawBatch (see gfx_draw.h).
// Compatibility front-end (FIFO / state / FlushVulkan) translates guest GX into a
// sealed GfxDrawBatch. Vulkan (VkGx_*) consumes only that batch — never GX FIFO
// bytes, never PPC structures, and never mutable g_gx during draw recording.
//
// Ownership after NativeRender_SealDrawBatch / SubmitDraw:
//   - verts / indices: owned by the FlushVulkan builder for the duration of the
//     synchronous SubmitDraw call (copied into Vulkan rings before return).
//   - tex[].rgba / mipRgba: owned by FlushVulkan decode scratch (or EFB-copy
//     cache via efbCopyAddr); Vulkan UploadTex copies before return.
//   - xfmem: host-owned snapshot in NativeRender (sealed); Vulkan must not read
//     g_gx.xfmem.
//   - vs / ps / vsKey / psKey: value members of the batch (host-owned).
//
// Frame ops that are not draws (clear / XFB present) use NativeRender_* wrappers
// that forward to VkGx without exposing GX globals to the backend API surface.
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
};

const NativeRenderStats& NativeRender_Stats();
void NativeRender_ResetStats();

// Snapshot XF into host storage and retarget batch.xfmem. Idempotent when already sealed
// and xfDirty is false. Always enabled (A7a — no opt-in flag).
void NativeRender_SealDrawBatch(GfxDrawBatch& batch);

// True if batch.xfmem points at the NativeRender XF snapshot arena.
bool NativeRender_XfIsSealed(const GfxDrawBatch& batch);

// SealDrawBatch + VkGx_Draw. Vulkan flush path.
bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error);
