#include "native_render.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <new>
#include <vector>

// Forward decl — avoid pulling Vulkan headers into this TU (unit test + MinGW).
bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error);

namespace
{
NativeRenderStats s_stats{};

// Host-owned XF snapshot. Sized for A4n full payload (0x1000 floats).
alignas(16) float s_xfSnap[0x1000]{};

// A7b: two-slot ping-pong so seal N and seal N+1 do not alias. Sync SubmitDraw
// copies into Vulkan rings before return; a slot may be reused on seal N+2.
struct GeomSlot
{
    std::vector<HostVertex> verts;
    std::vector<uint32_t> indices;
};
GeomSlot s_geom[2]{};
unsigned s_geomWrite = 0;

// Soft cap — matches practical VkGx ring capacity class; overflow → seal fail.
constexpr uint64_t kMaxGeomBytes = 64ull * 1024ull * 1024ull;

bool GeomPointsAtSlot(const GfxDrawBatch& batch, unsigned i)
{
    const GeomSlot& s = s_geom[i];
    if (batch.vertCount == 0 && batch.indexCount == 0)
        return batch.verts == nullptr && batch.indices == nullptr;
    if (batch.vertCount > 0)
    {
        if (s.verts.size() != batch.vertCount) return false;
        if (batch.verts != s.verts.data()) return false;
    }
    else if (batch.verts != nullptr)
        return false;
    if (batch.indexCount > 0)
    {
        if (s.indices.size() != batch.indexCount) return false;
        if (batch.indices != s.indices.data()) return false;
    }
    else if (batch.indices != nullptr)
        return false;
    return true;
}

void ClearGeomPointers(GfxDrawBatch& batch)
{
    batch.verts = nullptr;
    batch.vertCount = 0;
    batch.indices = nullptr;
    batch.indexCount = 0;
}

bool SealXf(GfxDrawBatch& batch)
{
    if (!batch.xfmem || batch.xfFloatCount == 0)
        return true;
    const uint32_t n = std::min(batch.xfFloatCount, (uint32_t)(sizeof(s_xfSnap) / sizeof(s_xfSnap[0])));
    if (batch.xfmem == s_xfSnap && !batch.xfDirty)
    {
        s_stats.xfAlreadySealed++;
        return true;
    }
    std::memcpy(s_xfSnap, batch.xfmem, (size_t)n * sizeof(float));
    batch.xfmem = s_xfSnap;
    s_stats.xfSeals++;
    s_stats.xfSealBytes += (uint64_t)n * sizeof(float);
    return true;
}

bool SealGeom(GfxDrawBatch& batch)
{
    // Empty draw: no geometry to seal (VkGx_Draw no-ops on indexCount==0).
    if (batch.indexCount == 0)
    {
        ClearGeomPointers(batch);
        s_stats.geomEmpty++;
        return true;
    }

    if (!batch.indices)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        return false;
    }
    if (batch.vertCount > 0 && !batch.verts)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        return false;
    }

    if (NativeRender_GeomIsSealed(batch))
    {
        s_stats.geomAlreadySealed++;
        return true;
    }

    const uint64_t vbytes = (uint64_t)batch.vertCount * sizeof(HostVertex);
    const uint64_t ibytes = (uint64_t)batch.indexCount * sizeof(uint32_t);
    if (batch.vertCount > 0 && vbytes / sizeof(HostVertex) != batch.vertCount)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        return false;
    }
    if (ibytes / sizeof(uint32_t) != batch.indexCount)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        return false;
    }
    if (vbytes > kMaxGeomBytes || ibytes > kMaxGeomBytes || vbytes + ibytes > kMaxGeomBytes)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        return false;
    }

    const unsigned slot = s_geomWrite % 2u;
    GeomSlot& dst = s_geom[slot];
    try
    {
        dst.verts.resize(batch.vertCount);
        dst.indices.resize(batch.indexCount);
    }
    catch (const std::bad_alloc&)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        dst.verts.clear();
        dst.indices.clear();
        return false;
    }

    if (batch.vertCount)
        std::memcpy(dst.verts.data(), batch.verts, (size_t)vbytes);
    std::memcpy(dst.indices.data(), batch.indices, (size_t)ibytes);

    batch.verts = batch.vertCount ? dst.verts.data() : nullptr;
    batch.indices = dst.indices.data();
    s_geomWrite++;

    s_stats.geomSeals++;
    s_stats.vertSealBytes += vbytes;
    s_stats.indexSealBytes += ibytes;
    return true;
}
} // namespace

const NativeRenderStats& NativeRender_Stats() { return s_stats; }

void NativeRender_ResetStats() { s_stats = {}; }

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch)
{
    return batch.xfmem == s_xfSnap;
}

bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch)
{
    return GeomPointsAtSlot(batch, 0) || GeomPointsAtSlot(batch, 1);
}

bool NativeRender_SealDrawBatch(GfxDrawBatch& batch)
{
    SealXf(batch);
    return SealGeom(batch);
}

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error)
{
    if (!NativeRender_SealDrawBatch(batch))
    {
        error = "NativeRender: geometry seal failed";
        s_stats.drawFails++;
        return false;
    }
    s_stats.drawsSubmitted++;
    // VkGx_Draw returns true when inactive / empty — preserve that contract.
    if (!VkGx_Draw(batch, error))
    {
        s_stats.drawFails++;
        return false;
    }
    return true;
}
