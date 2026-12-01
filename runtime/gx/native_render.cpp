#include "native_render.h"

#include <algorithm>
#include <cstring>

// Forward decl — avoid pulling Vulkan headers into this TU (unit test + MinGW).
bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error);

namespace
{
NativeRenderStats s_stats{};
// Host-owned XF snapshot. Sized for A4n full payload (0x1000 floats).
alignas(16) float s_xfSnap[0x1000]{};
} // namespace

const NativeRenderStats& NativeRender_Stats() { return s_stats; }

void NativeRender_ResetStats() { s_stats = {}; }

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch)
{
    return batch.xfmem == s_xfSnap;
}

void NativeRender_SealDrawBatch(GfxDrawBatch& batch)
{
    if (!batch.xfmem || batch.xfFloatCount == 0)
        return;
    const uint32_t n = std::min(batch.xfFloatCount, (uint32_t)(sizeof(s_xfSnap) / sizeof(s_xfSnap[0])));
    if (batch.xfmem == s_xfSnap && !batch.xfDirty)
    {
        s_stats.xfAlreadySealed++;
        return;
    }
    std::memcpy(s_xfSnap, batch.xfmem, (size_t)n * sizeof(float));
    batch.xfmem = s_xfSnap;
    s_stats.xfSeals++;
    s_stats.xfSealBytes += (uint64_t)n * sizeof(float);
}

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error)
{
    NativeRender_SealDrawBatch(batch);
    s_stats.drawsSubmitted++;
    // VkGx_Draw returns true when inactive / empty — preserve that contract.
    if (!VkGx_Draw(batch, error))
    {
        s_stats.drawFails++;
        return false;
    }
    return true;
}
