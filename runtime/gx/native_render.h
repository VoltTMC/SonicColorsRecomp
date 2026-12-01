#pragma once
// A7a–A7c — Host-native rendering contract at the GX→Vulkan boundary.
//
// Contract object: GfxDrawBatch (see gfx_draw.h).
// Compatibility front-end (FIFO / state / FlushVulkan) translates guest GX into a
// sealed GfxDrawBatch. Vulkan (VkGx_*) consumes only that batch — never GX FIFO
// bytes, never PPC structures, and never mutable g_gx during draw recording.
//
// Ownership after NativeRender_SealDrawBatch / SubmitDraw:
//   - verts / indices (A7b): host-owned ping-pong snapshot arenas.
//   - tex[] (A7c): sampler fields are value-snapshots on the bind; decoded RGBA
//     (when present) retargets to a shared host pixel cache keyed by
//     (key, contentHash). EFB / cache-hit binds seal identity only (no guest
//     texel pointers). Vulkan UploadTex still owns VkImage lifetime (A5q fences).
//   - xfmem (A7a): host-owned XF snapshot.
//   - vs / ps / vsKey / psKey: value members of the batch (host-owned).
//
// Sync submission / fences / queue behaviour are unchanged by A7a–A7c.
#include "gfx_draw.h"

#include <cstdint>
#include <string>

struct NativeRenderStats
{
    uint64_t drawsSubmitted = 0;
    uint64_t xfSeals = 0;
    uint64_t xfSealBytes = 0;
    uint64_t xfAlreadySealed = 0;
    uint64_t drawFails = 0;

    uint64_t geomSeals = 0;
    uint64_t vertSealBytes = 0;
    uint64_t indexSealBytes = 0;
    uint64_t geomAlreadySealed = 0;
    uint64_t geomSealFails = 0;
    uint64_t geomEmpty = 0;

    // A7c texture / sampler seal
    uint64_t texMapsSealed = 0;     // used maps processed
    uint64_t texPixelSeals = 0;     // new host pixel cache entries filled
    uint64_t texSealShared = 0;     // reused existing host pixel entry (no copy)
    uint64_t texSealBytes = 0;      // bytes copied into host pixel cache
    uint64_t texIdentityOnly = 0;   // key/hash/EFB sealed without rgba upload payload
    uint64_t texEfbSealed = 0;
    uint64_t texAlreadySealed = 0;
    uint64_t texSealFails = 0;
    uint64_t sampSealed = 0;        // sampler field snapshots (per used map)
    uint64_t texCacheEntries = 0;   // current host pixel cache size
};

const NativeRenderStats& NativeRender_Stats();
void NativeRender_ResetStats();

// Snapshot XF + geom + texture/sampler into host storage. Always enabled.
bool NativeRender_SealDrawBatch(GfxDrawBatch& batch);

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch);
bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch);
// True when every used tex map has host-owned pixels (or identity-only / EFB) and
// no live Flush decode-scratch pointers remain.
bool NativeRender_TexIsSealed(const GfxDrawBatch& batch);

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error);
