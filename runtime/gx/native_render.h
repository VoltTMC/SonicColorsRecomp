#pragma once
// A7a–A7d — Host-native rendering contract at the GX→Vulkan boundary.
//
// Contract object: GfxDrawBatch (see gfx_draw.h).
// Compatibility front-end translates guest GX into a sealed GfxDrawBatch.
// Vulkan consumes only that batch — never GX FIFO bytes, PPC structures, or
// mutable g_gx / live BP/TEV during draw recording.
//
// Ownership after NativeRender_SealDrawBatch / SubmitDraw:
//   - verts / indices (A7b): host ping-pong geom arenas.
//   - tex[] (A7c): shared host pixel cache + sealed sampler values.
//   - xfmem (A7a): host XF snapshot.
//   - vsKey / psKey (A7d): canonical host shader-identity cache (shared by exact
//     memcmp equality; hash is lookup accelerator only).
//   - vs / ps constants + blend/depth/cull/viewport (A7d): per-draw host snapshot
//     (ping-pong); independent when two draws share a shader identity.
//
// Sync submission / fences / queue behaviour are unchanged by A7a–A7d.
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

    uint64_t texMapsSealed = 0;
    uint64_t texPixelSeals = 0;
    uint64_t texSealShared = 0;
    uint64_t texSealBytes = 0;
    uint64_t texIdentityOnly = 0;
    uint64_t texEfbSealed = 0;
    uint64_t texAlreadySealed = 0;
    uint64_t texSealFails = 0;
    uint64_t sampSealed = 0;
    uint64_t texCacheEntries = 0;

    // A7d material / shader-key seal
    uint64_t matSeals = 0;          // successful material seals
    uint64_t matSealShared = 0;     // reused existing shader identity
    uint64_t matSealBytes = 0;      // bytes copied into identity + param slots
    uint64_t matAlreadySealed = 0;
    uint64_t matSealFails = 0;
    uint64_t matEmpty = 0;          // no shader keys needed (empty geom)
    uint64_t shaderIdentities = 0;  // unique canonical VSKey+PSKey entries
};

const NativeRenderStats& NativeRender_Stats();
void NativeRender_ResetStats();

bool NativeRender_SealDrawBatch(GfxDrawBatch& batch);

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch);
bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch);
bool NativeRender_TexIsSealed(const GfxDrawBatch& batch);
bool NativeRender_MaterialIsSealed(const GfxDrawBatch& batch);

// Hash accelerator for shader keys (not a proof of equality — use memcmp / ==).
uint64_t NativeRender_HashShaderKeys(const VSKey& vs, const PSKey& ps);

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error);
