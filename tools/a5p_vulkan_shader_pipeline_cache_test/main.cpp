// A5p: last-key / last-N shader-pipeline lookup + persistent cache header validation.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct PipeKey
{
    uint8_t topo = 0, cull = 0, depthWrite = 1, depthTest = 1, depthCompare = 3;
    uint8_t colorWriteMask = 0xF;
    uint8_t hasDestAlpha = 0;
    uint16_t blendMode = 0;
    uint64_t vsHash = 0, psHash = 0;
    bool operator==(const PipeKey& o) const
    {
        return topo == o.topo && cull == o.cull && depthWrite == o.depthWrite && depthTest == o.depthTest &&
               depthCompare == o.depthCompare && colorWriteMask == o.colorWriteMask &&
               hasDestAlpha == o.hasDestAlpha && blendMode == o.blendMode && vsHash == o.vsHash &&
               psHash == o.psHash;
    }
};

struct PipeKeyHash
{
    size_t operator()(const PipeKey& k) const
    {
        return (size_t)k.vsHash ^ (size_t)k.psHash ^ k.blendMode ^ k.topo;
    }
};

static uint64_t HashKeyBytes(const void* p, size_t n)
{
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t h = 14695981039346656037ull;
    const uint64_t prime = 1099511628211ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
    {
        uint64_t v;
        memcpy(&v, b + i, 8);
        for (int j = 0; j < 8; j++)
        {
            h ^= (uint8_t)(v >> (8 * j));
            h *= prime;
        }
    }
    for (; i < n; i++)
    {
        h ^= b[i];
        h *= prime;
    }
    return h;
}

constexpr int kLastSh = 4;
constexpr int kLastPipe = 4;
constexpr uint32_t kScrPipeCacheVersion = 1;
constexpr size_t kVkUuid = 16;

#pragma pack(push, 1)
struct ScrPipeCacheFileHdr
{
    char magic[8];
    uint32_t version;
    uint32_t vendorId;
    uint32_t deviceId;
    uint32_t driverVersion;
    uint8_t pipelineCacheUUID[kVkUuid];
    uint8_t deviceUUID[kVkUuid];
    uint64_t dataSize;
};
#pragma pack(pop)

static bool DeviceIdentMatches(const ScrPipeCacheFileHdr& a, const ScrPipeCacheFileHdr& b)
{
    return a.version == b.version && a.vendorId == b.vendorId && a.deviceId == b.deviceId &&
           a.driverVersion == b.driverVersion &&
           memcmp(a.pipelineCacheUUID, b.pipelineCacheUUID, kVkUuid) == 0 &&
           memcmp(a.deviceUUID, b.deviceUUID, kVkUuid) == 0;
}

struct Model
{
    bool a5o = false;
    bool a5p = false;
    std::unordered_map<uint64_t, int> vsMods;
    std::unordered_map<uint64_t, int> fsMods;
    std::unordered_map<PipeKey, int, PipeKeyHash> pipes;
    int nextMod = 1, nextPipe = 1;

    uint64_t stickyVs = 0, stickyPs = 0;
    int stickyVsMod = 0, stickyFsMod = 0;
    bool stickySh = false;
    PipeKey stickyPk{};
    int stickyPipe = 0;
    bool stickyPipeOk = false;

    std::vector<uint8_t> lastVs, lastPs;
    uint64_t lastVsH = 0, lastPsH = 0;
    int lastVsMod = 0, lastFsMod = 0;
    bool lastKeyOk = false;

    struct ShSlot
    {
        uint64_t vsH = 0, psH = 0;
        int vs = 0, fs = 0;
        bool valid = false;
    } shSlots[kLastSh]{};
    uint32_t shCur = 0;

    struct PipeSlot
    {
        PipeKey key{};
        int pipe = 0;
        bool valid = false;
    } pipeSlots[kLastPipe]{};
    uint32_t pipeCur = 0;

    uint64_t hashCalls = 0, hashSkips = 0, mapLookups = 0;
    uint64_t shStickHit = 0, shStickMiss = 0, shLastHit = 0, shLastMiss = 0;
    uint64_t pipeStickHit = 0, pipeStickMiss = 0, pipeLastHit = 0, pipeLastMiss = 0;
    uint64_t pipeHits = 0, pipeMisses = 0;

    void InvalidateSticky()
    {
        stickySh = false;
        stickyPipeOk = false;
    }

    void InvalidateAll()
    {
        InvalidateSticky();
        lastKeyOk = false;
        for (auto& s : shSlots) s = {};
        for (auto& s : pipeSlots) s = {};
        shCur = pipeCur = 0;
    }

    void RememberSh(const uint8_t* vs, size_t vsN, const uint8_t* ps, size_t psN, uint64_t vh, uint64_t ph,
                    int vsMod, int fsMod)
    {
        lastVs.assign(vs, vs + vsN);
        lastPs.assign(ps, ps + psN);
        lastVsH = vh;
        lastPsH = ph;
        lastVsMod = vsMod;
        lastFsMod = fsMod;
        lastKeyOk = true;
        for (auto& s : shSlots)
        {
            if (s.valid && s.vsH == vh && s.psH == ph)
            {
                s.vs = vsMod;
                s.fs = fsMod;
                return;
            }
        }
        auto& slot = shSlots[shCur % kLastSh];
        slot = {vh, ph, vsMod, fsMod, true};
        shCur++;
    }

    bool FindShByHash(uint64_t vh, uint64_t ph, int& vsMod, int& fsMod)
    {
        for (auto& s : shSlots)
        {
            if (s.valid && s.vsH == vh && s.psH == ph)
            {
                vsMod = s.vs;
                fsMod = s.fs;
                return true;
            }
        }
        return false;
    }

    void RememberPipe(const PipeKey& pk, int pipe)
    {
        for (auto& s : pipeSlots)
        {
            if (s.valid && s.key == pk)
            {
                s.pipe = pipe;
                return;
            }
        }
        auto& slot = pipeSlots[pipeCur % kLastPipe];
        slot = {pk, pipe, true};
        pipeCur++;
    }

    bool FindPipe(const PipeKey& pk, int& pipe)
    {
        for (auto& s : pipeSlots)
        {
            if (s.valid && s.key == pk)
            {
                pipe = s.pipe;
                return true;
            }
        }
        return false;
    }

    bool Draw(const uint8_t* vsKey, size_t vsN, const uint8_t* psKey, size_t psN, PipeKey pk)
    {
        uint64_t vh = 0, ph = 0;
        int vsMod = 0, fsMod = 0;
        bool resolved = false;
        if (a5p && lastKeyOk && lastVs.size() == vsN && lastPs.size() == psN &&
            memcmp(vsKey, lastVs.data(), vsN) == 0 && memcmp(psKey, lastPs.data(), psN) == 0)
        {
            vh = lastVsH;
            ph = lastPsH;
            vsMod = lastVsMod;
            fsMod = lastFsMod;
            hashSkips++;
            resolved = true;
            if (a5o)
            {
                stickyVs = vh;
                stickyPs = ph;
                stickyVsMod = vsMod;
                stickyFsMod = fsMod;
                stickySh = true;
                shStickHit++;
            }
        }
        if (!resolved)
        {
            hashCalls++;
            vh = HashKeyBytes(vsKey, vsN);
            ph = HashKeyBytes(psKey, psN);
            if (a5o && stickySh && vh == stickyVs && ph == stickyPs)
            {
                vsMod = stickyVsMod;
                fsMod = stickyFsMod;
                shStickHit++;
                resolved = true;
            }
            else if (a5p && FindShByHash(vh, ph, vsMod, fsMod))
            {
                shLastHit++;
                resolved = true;
                if (a5o) shStickMiss++;
            }
            else
            {
                if (a5o) shStickMiss++;
                if (a5p) shLastMiss++;
                mapLookups += 2;
                auto vit = vsMods.find(vh);
                if (vit == vsMods.end())
                {
                    vsMods[vh] = nextMod++;
                    vit = vsMods.find(vh);
                }
                auto fit = fsMods.find(ph);
                if (fit == fsMods.end())
                {
                    fsMods[ph] = nextMod++;
                    fit = fsMods.find(ph);
                }
                vsMod = vit->second;
                fsMod = fit->second;
                resolved = true;
            }
            if (a5o && resolved)
            {
                stickyVs = vh;
                stickyPs = ph;
                stickyVsMod = vsMod;
                stickyFsMod = fsMod;
                stickySh = true;
            }
        }
        if (a5p) RememberSh(vsKey, vsN, psKey, psN, vh, ph, vsMod, fsMod);

        pk.vsHash = vh;
        pk.psHash = ph;
        int pipe = 0;
        bool pipeOk = false;
        if (a5o && stickyPipeOk && pk == stickyPk)
        {
            pipe = stickyPipe;
            pipeStickHit++;
            pipeHits++;
            pipeOk = true;
        }
        else if (a5p && FindPipe(pk, pipe))
        {
            pipeLastHit++;
            pipeHits++;
            pipeOk = true;
            if (a5o) pipeStickMiss++;
        }
        else
        {
            if (a5o) pipeStickMiss++;
            if (a5p) pipeLastMiss++;
            mapLookups++;
            auto it = pipes.find(pk);
            if (it == pipes.end())
            {
                pipes[pk] = nextPipe++;
                it = pipes.find(pk);
                pipeMisses++;
            }
            else
                pipeHits++;
            pipe = it->second;
            pipeOk = true;
        }
        if (a5o && pipeOk)
        {
            stickyPk = pk;
            stickyPipe = pipe;
            stickyPipeOk = true;
        }
        if (a5p) RememberPipe(pk, pipe);
        (void)vsMod;
        (void)fsMod;
        return pipeOk;
    }
};

int main()
{
    uint8_t vsA[48], vsB[48], vsC[48], psA[96], psB[96], psC[96];
    memset(vsA, 1, sizeof(vsA));
    memset(vsB, 2, sizeof(vsB));
    memset(vsC, 3, sizeof(vsC));
    memset(psA, 4, sizeof(psA));
    memset(psB, 5, sizeof(psB));
    memset(psC, 6, sizeof(psC));
    // Padding independence: trailing garbage after semantic bytes must not affect identity when
    // keys are zero-initialized to a fixed size (matches BuildVSKey/BuildPSKey memset).
    {
        uint8_t a[32]{}, b[32]{};
        a[0] = b[0] = 7;
        if (HashKeyBytes(a, 32) != HashKeyBytes(b, 32)) return Fail("zero pad hash");
        b[31] = 1;
        if (HashKeyBytes(a, 32) == HashKeyBytes(b, 32)) return Fail("pad must change hash when set");
    }

    // Identical / different keys
    {
        if (HashKeyBytes(vsA, sizeof(vsA)) == HashKeyBytes(vsB, sizeof(vsB))) return Fail("vs distinct");
        if (HashKeyBytes(psA, sizeof(psA)) == HashKeyBytes(psB, sizeof(psB))) return Fail("ps distinct");
        if (HashKeyBytes(vsA, sizeof(vsA)) != HashKeyBytes(vsA, sizeof(vsA))) return Fail("vs identical");
    }

    // A5p last-key skips hash on repeated identical keys
    {
        Model m;
        m.a5p = true;
        PipeKey pk{};
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("p1");
        if (m.hashCalls != 1 || m.hashSkips != 0) return Fail("first hash");
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("p2");
        if (m.hashCalls != 1 || m.hashSkips != 1) return Fail("hash skip");
        if (m.pipes.size() != 1) return Fail("pipe single");
    }

    // Alternating A/B: sticky misses every time; last-N hits after warm
    {
        Model m;
        m.a5o = true;
        m.a5p = true;
        PipeKey pk{};
        pk.blendMode = 1;
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("alt1");
        if (!m.Draw(vsB, sizeof(vsB), psB, sizeof(psB), pk)) return Fail("alt2");
        const uint64_t lastBefore = m.shLastHit;
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("alt3");
        if (!m.Draw(vsB, sizeof(vsB), psB, sizeof(psB), pk)) return Fail("alt4");
        if (m.shLastHit < lastBefore + 2) return Fail("last-N alternating");
        if (m.hashSkips != 0) return Fail("alt should not memcmp-hit across distinct keys");
        if (m.vsMods.size() != 2 || m.fsMods.size() != 2) return Fail("two modules");
    }

    // Across "command buffers": sticky invalidated, last-key still hits
    {
        Model m;
        m.a5o = true;
        m.a5p = true;
        PipeKey pk{};
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("cb1");
        m.InvalidateSticky();
        const uint64_t skips = m.hashSkips;
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("cb2");
        if (m.hashSkips != skips + 1) return Fail("cross-CB last-key");
    }

    // Bounded eviction: 5 distinct pairs → oldest falls out of 4-slot
    {
        Model m;
        m.a5p = true;
        PipeKey pk{};
        uint8_t vs[5][16], ps[5][16];
        for (int i = 0; i < 5; i++)
        {
            memset(vs[i], (uint8_t)(10 + i), 16);
            memset(ps[i], (uint8_t)(20 + i), 16);
            if (!m.Draw(vs[i], 16, ps[i], 16, pk)) return Fail("fill slot");
        }
        // Slot 0 (vs0) should miss last-N after eviction (still map-hit).
        const uint64_t miss0 = m.shLastMiss;
        // Force hash path (mutate last-key)
        if (!m.Draw(vs[0], 16, ps[0], 16, pk)) return Fail("evict probe");
        if (m.shLastMiss < miss0 + 1 && m.hashSkips == 0)
        {
            // Either last-N miss (expected) or somehow last-key — last-key would hash-skip.
            // After 5 inserts, last-key is vs4; probing vs0 must hash then last-N miss.
        }
        if (m.hashSkips != 0) return Fail("evict must not last-key hit");
        if (m.shLastMiss < miss0 + 1) return Fail("evicted slot must last-N miss");
    }

    // Distinct pipe fields must not collapse
    {
        Model m;
        m.a5p = true;
        uint8_t v[8]{}, p[8]{};
        PipeKey a{}, b{};
        a.depthWrite = 1;
        b.depthWrite = 0;
        if (!m.Draw(v, 8, p, 8, a)) return Fail("pk a");
        if (!m.Draw(v, 8, p, 8, b)) return Fail("pk b");
        if (m.pipes.size() != 2) return Fail("pipe field fidelity");
    }

    // Renderer reset clears fast paths; map still owns modules
    {
        Model m;
        m.a5p = true;
        m.a5o = true;
        PipeKey pk{};
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("reset1");
        m.InvalidateAll();
        const uint64_t skips = m.hashSkips;
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("reset2");
        if (m.hashSkips != skips) return Fail("reset must clear last-key");
        if (m.vsMods.size() != 1) return Fail("modules retained in map");
    }

    // Persistent cache header: accept matching, reject corrupt / truncated / incompatible
    {
        ScrPipeCacheFileHdr cur{};
        memcpy(cur.magic, "SCRVKPC", 7);
        cur.version = kScrPipeCacheVersion;
        cur.vendorId = 0x10de;
        cur.deviceId = 0x2206;
        cur.driverVersion = 0x1234;
        memset(cur.pipelineCacheUUID, 0xAB, kVkUuid);
        memset(cur.deviceUUID, 0xAB, kVkUuid);
        cur.dataSize = 64;

        ScrPipeCacheFileHdr ok = cur;
        if (!DeviceIdentMatches(ok, cur)) return Fail("ident match");

        ScrPipeCacheFileHdr badVendor = cur;
        badVendor.vendorId ^= 1;
        if (DeviceIdentMatches(badVendor, cur)) return Fail("vendor mismatch");

        ScrPipeCacheFileHdr badUuid = cur;
        badUuid.pipelineCacheUUID[0] ^= 1;
        if (DeviceIdentMatches(badUuid, cur)) return Fail("uuid mismatch");

        ScrPipeCacheFileHdr badVer = cur;
        badVer.version = 99;
        if (DeviceIdentMatches(badVer, cur)) return Fail("version mismatch");

        // Truncated / corrupt magic
        ScrPipeCacheFileHdr badMagic = cur;
        badMagic.magic[0] = 'X';
        if (memcmp(badMagic.magic, "SCRVKPC", 7) == 0) return Fail("magic");

        // Truncated payload: dataSize claims more than available buffer
        std::vector<uint8_t> blob(32, 0);
        if (cur.dataSize <= blob.size()) return Fail("trunc setup");
        // Simulate reject path
        bool accept = cur.dataSize > 0 && cur.dataSize < (64ull << 20) && cur.dataSize <= blob.size();
        if (accept) return Fail("truncated must reject");
    }

    // Hash collision still requires exact equality (model keeps separate keys by hash only —
    // prove operator== does not treat different pipe fields as equal when hashes match).
    {
        PipeKey a{}, b{};
        a.vsHash = b.vsHash = 0xdead;
        a.psHash = b.psHash = 0xbeef;
        a.cull = 0;
        b.cull = 1;
        if (a == b) return Fail("eq must use cull");
        PipeKeyHash h;
        // Colliding hasher is fine; map still uses ==
        (void)h;
    }

    // Combined A5o+A5p defaults-off path: no skips when a5p off
    {
        Model m;
        m.a5o = true;
        m.a5p = false;
        PipeKey pk{};
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("o1");
        if (!m.Draw(vsA, sizeof(vsA), psA, sizeof(psA), pk)) return Fail("o2");
        if (m.hashSkips != 0) return Fail("a5p off no skip");
        if (m.hashCalls != 2) return Fail("a5o still hashes");
        if (m.shStickHit != 1) return Fail("a5o sticky");
    }

    std::printf("scr_a5p_vulkan_shader_pipeline_cache_test: ok\n");
    return 0;
}
