#include "native_render.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#include <unordered_map>
#include <vector>

bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error);

namespace
{
NativeRenderStats s_stats{};

alignas(16) float s_xfSnap[0x1000]{};

struct GeomSlot
{
    std::vector<HostVertex> verts;
    std::vector<uint32_t> indices;
};
GeomSlot s_geom[2]{};
unsigned s_geomWrite = 0;
constexpr uint64_t kMaxGeomBytes = 64ull * 1024ull * 1024ull;

// A7c: shared immutable host RGBA keyed by texture identity + content hash.
struct HostTexPixels
{
    uint64_t key = 0;
    uint64_t contentHash = 0;
    uint32_t levels = 1;
    uint32_t mipW[16]{};
    uint32_t mipH[16]{};
    std::vector<uint32_t> mip[16];
    uint64_t lastGen = 0;
};

std::unordered_map<uint64_t, std::unique_ptr<HostTexPixels>> s_texPixels;
uint64_t s_texSealGen = 0;
constexpr uint64_t kMaxTexEntryBytes = 64ull * 1024ull * 1024ull;
constexpr size_t kMaxTexEntries = 512;

struct TexSealSlot
{
    GfxTexBind binds[8]{};
};
TexSealSlot s_texSlots[2]{};
unsigned s_texWrite = 0;

uint64_t MixTexId(uint64_t key, uint64_t contentHash)
{
    return key ^ (contentHash * 0x9E3779B97F4A7C15ull);
}

bool PtrInHostTex(const uint32_t* p)
{
    if (!p) return false;
    for (auto& kv : s_texPixels)
    {
        HostTexPixels* e = kv.second.get();
        if (!e) continue;
        for (uint32_t lv = 0; lv < e->levels && lv < 16; lv++)
        {
            if (!e->mip[lv].empty() && p >= e->mip[lv].data() &&
                p < e->mip[lv].data() + e->mip[lv].size())
                return true;
        }
    }
    return false;
}

bool MapIsSealed(const GfxTexBind& t)
{
    if (!t.use) return true;
    if (t.efbCopyAddr)
        return t.rgba == nullptr; // EFB identity path — no guest pixels
    if (!t.rgba)
        return true; // Vulkan tex-cache hit / identity-only
    return PtrInHostTex(t.rgba);
}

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
    if (batch.indexCount == 0)
    {
        ClearGeomPointers(batch);
        s_stats.geomEmpty++;
        return true;
    }
    if (!batch.indices || (batch.vertCount > 0 && !batch.verts))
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
    if ((batch.vertCount > 0 && vbytes / sizeof(HostVertex) != batch.vertCount) ||
        ibytes / sizeof(uint32_t) != batch.indexCount || vbytes > kMaxGeomBytes ||
        ibytes > kMaxGeomBytes || vbytes + ibytes > kMaxGeomBytes)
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

bool TexPtrLiveInSlots(const uint32_t* p)
{
    if (!p) return false;
    for (unsigned s = 0; s < 2; s++)
    {
        for (int m = 0; m < 8; m++)
        {
            const GfxTexBind& t = s_texSlots[s].binds[m];
            if (t.rgba == p) return true;
            for (uint32_t lv = 0; lv < 16; lv++)
                if (t.mipRgba[lv] == p) return true;
        }
    }
    return false;
}

void PruneTexCache()
{
    if (s_texPixels.size() <= kMaxTexEntries) return;
    // Drop oldest unused entries (not referenced by either seal slot).
    std::vector<std::pair<uint64_t, uint64_t>> ages;
    ages.reserve(s_texPixels.size());
    for (auto& kv : s_texPixels)
        ages.push_back({kv.second->lastGen, kv.first});
    std::sort(ages.begin(), ages.end());
    for (auto& a : ages)
    {
        if (s_texPixels.size() <= kMaxTexEntries / 2) break;
        auto it = s_texPixels.find(a.second);
        if (it == s_texPixels.end()) continue;
        HostTexPixels* e = it->second.get();
        bool live = false;
        for (uint32_t lv = 0; lv < e->levels && lv < 16; lv++)
        {
            if (!e->mip[lv].empty() && TexPtrLiveInSlots(e->mip[lv].data()))
            {
                live = true;
                break;
            }
        }
        if (!live) s_texPixels.erase(it);
    }
    s_stats.texCacheEntries = s_texPixels.size();
}

bool SealTex(GfxDrawBatch& batch)
{
    if (NativeRender_TexIsSealed(batch))
    {
        s_stats.texAlreadySealed++;
        return true;
    }

    const unsigned slot = s_texWrite % 2u;
    TexSealSlot& dst = s_texSlots[slot];
    s_texSealGen++;

    for (int m = 0; m < 8; m++)
    {
        GfxTexBind t = batch.tex[m]; // value-copy sampler + identity
        if (!t.use)
        {
            dst.binds[m] = {};
            continue;
        }

        s_stats.texMapsSealed++;
        s_stats.sampSealed++; // wrap/filter/LOD already snapshotted in `t`

        if (t.efbCopyAddr)
        {
            t.rgba = nullptr;
            for (auto& p : t.mipRgba)
                p = nullptr;
            dst.binds[m] = t;
            s_stats.texEfbSealed++;
            continue;
        }

        if (!t.rgba)
        {
            // Identity-only (VkGx tex-cache hit / no upload payload this flush).
            for (auto& p : t.mipRgba)
                p = nullptr;
            dst.binds[m] = t;
            s_stats.texIdentityOnly++;
            continue;
        }

        const uint32_t levels = std::max(1u, std::min(t.levels, 16u));
        uint64_t needBytes = 0;
        for (uint32_t lv = 0; lv < levels; lv++)
        {
            const uint32_t mw = lv == 0 ? t.w : (t.mipW[lv] ? t.mipW[lv] : 0);
            const uint32_t mh = lv == 0 ? t.h : (t.mipH[lv] ? t.mipH[lv] : 0);
            if (!mw || !mh)
            {
                s_stats.texSealFails++;
                return false;
            }
            const uint64_t nb = (uint64_t)mw * mh * sizeof(uint32_t);
            if (nb / sizeof(uint32_t) / mw != mh)
            {
                s_stats.texSealFails++;
                return false;
            }
            needBytes += nb;
        }
        if (needBytes == 0 || needBytes > kMaxTexEntryBytes)
        {
            s_stats.texSealFails++;
            return false;
        }

        if (PtrInHostTex(t.rgba))
        {
            // Already host pixels (re-seal of sealed batch).
            dst.binds[m] = t;
            s_stats.texSealShared++;
            continue;
        }

        const uint64_t hk = MixTexId(t.key, t.contentHash);
        HostTexPixels* px = nullptr;
        auto it = s_texPixels.find(hk);
        if (it != s_texPixels.end() && it->second && it->second->key == t.key &&
            it->second->contentHash == t.contentHash && it->second->levels == levels)
        {
            px = it->second.get();
            s_stats.texSealShared++;
        }
        else
        {
            try
            {
                auto owned = std::make_unique<HostTexPixels>();
                owned->key = t.key;
                owned->contentHash = t.contentHash;
                owned->levels = levels;
                for (uint32_t lv = 0; lv < levels; lv++)
                {
                    const uint32_t* srcPx = lv == 0 ? t.rgba : t.mipRgba[lv];
                    const uint32_t mw = lv == 0 ? t.w : t.mipW[lv];
                    const uint32_t mh = lv == 0 ? t.h : t.mipH[lv];
                    if (!srcPx)
                    {
                        s_stats.texSealFails++;
                        return false;
                    }
                    owned->mipW[lv] = mw;
                    owned->mipH[lv] = mh;
                    owned->mip[lv].resize((size_t)mw * mh);
                    std::memcpy(owned->mip[lv].data(), srcPx, (size_t)mw * mh * sizeof(uint32_t));
                }
                px = owned.get();
                s_texPixels[hk] = std::move(owned);
                s_stats.texPixelSeals++;
                s_stats.texSealBytes += needBytes;
            }
            catch (const std::bad_alloc&)
            {
                s_stats.texSealFails++;
                return false;
            }
        }

        px->lastGen = s_texSealGen;
        t.levels = levels;
        t.rgba = px->mip[0].data();
        t.mipW[0] = px->mipW[0];
        t.mipH[0] = px->mipH[0];
        t.mipRgba[0] = px->mip[0].data();
        for (uint32_t lv = 1; lv < 16; lv++)
        {
            if (lv < levels)
            {
                t.mipRgba[lv] = px->mip[lv].data();
                t.mipW[lv] = px->mipW[lv];
                t.mipH[lv] = px->mipH[lv];
            }
            else
            {
                t.mipRgba[lv] = nullptr;
                t.mipW[lv] = 0;
                t.mipH[lv] = 0;
            }
        }
        dst.binds[m] = t;
    }

    for (int m = 0; m < 8; m++)
        batch.tex[m] = dst.binds[m];
    s_texWrite++;
    s_stats.texCacheEntries = s_texPixels.size();
    PruneTexCache();
    return true;
}
} // namespace

const NativeRenderStats& NativeRender_Stats() { return s_stats; }

void NativeRender_ResetStats()
{
    s_stats = {};
    // Keep caches; tests that need isolation clear via process restart.
}

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch) { return batch.xfmem == s_xfSnap; }

bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch)
{
    return GeomPointsAtSlot(batch, 0) || GeomPointsAtSlot(batch, 1);
}

bool NativeRender_TexIsSealed(const GfxDrawBatch& batch)
{
    for (int m = 0; m < 8; m++)
    {
        if (!MapIsSealed(batch.tex[m])) return false;
    }
    return true;
}

bool NativeRender_SealDrawBatch(GfxDrawBatch& batch)
{
    SealXf(batch);
    if (!SealGeom(batch)) return false;
    if (!SealTex(batch)) return false;
    return true;
}

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error)
{
    if (!NativeRender_SealDrawBatch(batch))
    {
        error = "NativeRender: seal failed";
        s_stats.drawFails++;
        return false;
    }
    s_stats.drawsSubmitted++;
    if (!VkGx_Draw(batch, error))
    {
        s_stats.drawFails++;
        return false;
    }
    return true;
}
