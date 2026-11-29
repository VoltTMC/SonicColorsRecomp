// A5q: texture-cache identity — contentHash, isCI, TLUT, dims/fmt, mip, sticky invalidate.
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

static uint64_t Hash64(const void* data, size_t n, uint64_t seed = 0x9E3779B97F4A7C15ull)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = seed;
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 0x100000001B3ull;
    }
    return h;
}

static uint64_t MakeTexKey(uint32_t addr, uint32_t fmt, uint32_t w, uint32_t h, bool hasMips, bool isCI)
{
    return (uint64_t)addr | ((uint64_t)fmt << 32) | ((uint64_t)w << 36) | ((uint64_t)h << 47) |
           ((uint64_t)(hasMips ? 1 : 0) << 58) | ((uint64_t)(isCI ? 1 : 0) << 59);
}

struct TexEntry
{
    int viewId = 0;
    uint64_t hash = 0;
    uint32_t gen = 0;
};

struct StickyDesc
{
    bool valid = false;
    int views[8]{};
    uint32_t viewGen[8]{};
    void Invalidate() { valid = false; }
};

struct TexCache
{
    std::unordered_map<uint64_t, TexEntry> map;
    int nextView = 1;
    uint32_t nextGen = 1;
    int hits = 0, hashMiss = 0, uploads = 0;
    std::vector<int> retired;
    StickyDesc sticky;

    bool Valid(uint64_t key, uint64_t hash) const
    {
        auto it = map.find(key);
        return it != map.end() && it->second.viewId != 0 && it->second.hash == hash;
    }

    int LookupOrUpload(uint64_t key, uint64_t hash)
    {
        auto it = map.find(key);
        if (it != map.end() && it->second.viewId && it->second.hash == hash)
        {
            hits++;
            return it->second.viewId;
        }
        if (it != map.end() && it->second.viewId && it->second.hash != hash)
        {
            hashMiss++;
            retired.push_back(it->second.viewId);
            sticky.Invalidate(); // mirrors production InvalidateStickyDesc on retire
        }
        TexEntry e;
        e.viewId = nextView++;
        e.hash = hash;
        e.gen = nextGen++;
        map[key] = e;
        uploads++;
        return e.viewId;
    }
};

int main()
{
    // isCI bit distinguishes CI from non-CI at same EA.
    {
        uint64_t a = MakeTexKey(0x80001000, 6, 64, 64, false, false);
        uint64_t ci = MakeTexKey(0x80001000, 8, 64, 64, false, true);
        if (a == ci) return Fail("isCI must change key");
        uint64_t dim = MakeTexKey(0x80001000, 6, 128, 64, false, false);
        if (a == dim) return Fail("dims must change key");
        uint64_t fmt = MakeTexKey(0x80001000, 7, 64, 64, false, false);
        if (a == fmt) return Fail("fmt must change key");
        uint64_t mip = MakeTexKey(0x80001000, 6, 64, 64, true, false);
        if (a == mip) return Fail("hasMips must change key");
    }

    // Unchanged contents → reuse; RAM overwrite → new view + sticky clear.
    {
        TexCache c;
        uint8_t ramA[64], ramB[64];
        memset(ramA, 0x11, sizeof(ramA));
        memset(ramB, 0x22, sizeof(ramB));
        uint64_t key = MakeTexKey(0x80002000, 6, 4, 4, false, false);
        uint64_t hA = Hash64(ramA, sizeof(ramA));
        uint64_t hB = Hash64(ramB, sizeof(ramB));
        int v1 = c.LookupOrUpload(key, hA);
        c.sticky.views[0] = v1;
        c.sticky.valid = true;
        int v2 = c.LookupOrUpload(key, hA);
        if (v1 != v2 || c.hits != 1) return Fail("same content reuse");
        if (!c.sticky.valid) return Fail("sticky must survive hit");
        int v3 = c.LookupOrUpload(key, hB);
        if (v3 == v1) return Fail("content change must new view");
        if (c.hashMiss != 1 || c.retired.size() != 1) return Fail("hash miss retire");
        if (c.sticky.valid) return Fail("sticky must clear on hash miss");
        if (c.Valid(key, hA)) return Fail("stale hash invalid");
        if (!c.Valid(key, hB)) return Fail("new hash valid");
    }

    // CI: TLUT change invalidates even when index bytes match.
    {
        uint8_t idx[32];
        memset(idx, 1, sizeof(idx));
        uint8_t palA[32], palB[32];
        memset(palA, 0xAA, sizeof(palA));
        memset(palB, 0xBB, sizeof(palB));
        uint64_t base = Hash64(idx, sizeof(idx));
        uint64_t hA = Hash64(palA, sizeof(palA), base) ^ 1u;
        uint64_t hB = Hash64(palB, sizeof(palB), base) ^ 1u;
        uint64_t hC = Hash64(palA, sizeof(palA), base) ^ 2u; // tlutFmt
        if (hA == hB || hA == hC) return Fail("tlut/fmt must affect hash");
        TexCache c;
        uint64_t key = MakeTexKey(0x80003000, 8, 8, 8, false, true);
        if (c.LookupOrUpload(key, hA) == c.LookupOrUpload(key, hB)) return Fail("tlut reupload");
        if (c.LookupOrUpload(key, hA) == c.LookupOrUpload(key, hC)) return Fail("tlutFmt reupload");
    }

    // Mip payload change: hash covers all levels' guest bytes.
    {
        uint8_t mip0[16], mip1a[4], mip1b[4];
        memset(mip0, 0x33, sizeof(mip0));
        memset(mip1a, 0x44, sizeof(mip1a));
        memset(mip1b, 0x55, sizeof(mip1b));
        uint64_t hA = Hash64(mip1a, sizeof(mip1a), Hash64(mip0, sizeof(mip0)));
        uint64_t hB = Hash64(mip1b, sizeof(mip1b), Hash64(mip0, sizeof(mip0)));
        if (hA == hB) return Fail("mip contents must affect hash");
        TexCache c;
        uint64_t key = MakeTexKey(0x80004000, 6, 4, 4, true, false);
        if (c.LookupOrUpload(key, hA) == c.LookupOrUpload(key, hB)) return Fail("mip reupload");
    }

    // contentHash==0 must never validate as a hit (VkGx_TexCacheValid).
    {
        TexCache c;
        uint64_t key = MakeTexKey(0x80005000, 6, 8, 8, false, false);
        c.LookupOrUpload(key, 99);
        auto texCacheValid = [](const TexCache& cache, uint64_t k, uint64_t h) {
            if (!h) return false;
            return cache.Valid(k, h);
        };
        if (texCacheValid(c, key, 0)) return Fail("zero contentHash must not validate");
        if (!texCacheValid(c, key, 99)) return Fail("nonzero hash must validate");
    }

    // EFB-copy identity is separate from RAM key (addr alone insufficient).
    {
        uint32_t efbGenA = 10, efbGenB = 11;
        uint64_t copyKey = 0x90001000ull;
        if ((copyKey ^ efbGenA) == (copyKey ^ efbGenB)) return Fail("efb gen must distinguish");
    }

    std::printf("scr_a5q_texture_identity_test: ok\n");
    return 0;
}
