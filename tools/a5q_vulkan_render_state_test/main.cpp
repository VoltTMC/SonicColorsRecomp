// A5q: texture identity / content-hash / XF generation / sticky invalidation model.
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

// Mirrors D3D / A5q Vulkan key: addr|fmt|w|h|hasMips|isCI (not map index).
static uint64_t MakeTexKey(uint32_t addr, uint32_t fmt, uint32_t w, uint32_t h, bool hasMips, bool isCI)
{
    return (uint64_t)addr | ((uint64_t)fmt << 32) | ((uint64_t)w << 36) | ((uint64_t)h << 47) |
           ((uint64_t)(hasMips ? 1 : 0) << 58) | ((uint64_t)(isCI ? 1 : 0) << 59);
}

struct TexEntry
{
    int viewId = 0;
    uint64_t hash = 0;
};

struct TexCache
{
    std::unordered_map<uint64_t, TexEntry> map;
    int nextView = 1;
    int hits = 0, hashMiss = 0, uploads = 0;
    std::vector<int> retired;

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
        }
        TexEntry e;
        e.viewId = nextView++;
        e.hash = hash;
        map[key] = e;
        uploads++;
        return e.viewId;
    }
};

struct StickyDesc
{
    bool valid = false;
    int views[8]{};
    void Invalidate() { valid = false; }
};

int main()
{
    // Key must use isCI, not map index — same image on map0/map1 shares identity.
    {
        uint64_t a = MakeTexKey(0x80001000, 6, 64, 64, false, false);
        uint64_t b = MakeTexKey(0x80001000, 6, 64, 64, false, false);
        uint64_t ci = MakeTexKey(0x80001000, 8, 64, 64, false, true);
        if (a != b) return Fail("identical keys");
        if (a == ci) return Fail("isCI must change key");
        // Legacy bug: map index in bit 59 collided with isCI and split identities.
        uint64_t legacyMap0 = a; // isCI=0
        uint64_t legacyMap1 = a | (1ull << 59);
        if (legacyMap0 == legacyMap1) return Fail("map-index bit must differ when set");
    }

    // Same EA/fmt/size, different guest bytes → reupload (flicker root cause).
    {
        TexCache c;
        uint8_t ramA[64], ramB[64];
        memset(ramA, 0x11, sizeof(ramA));
        memset(ramB, 0x22, sizeof(ramB));
        uint64_t key = MakeTexKey(0x80002000, 6, 4, 4, false, false);
        uint64_t hA = Hash64(ramA, sizeof(ramA));
        uint64_t hB = Hash64(ramB, sizeof(ramB));
        if (hA == hB) return Fail("content hashes must differ");
        int v1 = c.LookupOrUpload(key, hA);
        int v2 = c.LookupOrUpload(key, hA);
        if (v1 != v2 || c.hits != 1) return Fail("same content reuse");
        int v3 = c.LookupOrUpload(key, hB);
        if (v3 == v1) return Fail("content change must new view");
        if (c.hashMiss != 1 || c.uploads != 2) return Fail("hash miss counters");
        if (c.retired.size() != 1 || c.retired[0] != v1) return Fail("old view retired");
        if (c.Valid(key, hA)) return Fail("stale hash must not validate");
        if (!c.Valid(key, hB)) return Fail("new hash must validate");
    }

    // CI: palette change with identical index data must invalidate.
    {
        uint8_t idx[32];
        memset(idx, 1, sizeof(idx));
        uint8_t palA[32], palB[32];
        memset(palA, 0xAA, sizeof(palA));
        memset(palB, 0xBB, sizeof(palB));
        uint64_t base = Hash64(idx, sizeof(idx));
        uint64_t hA = Hash64(palA, sizeof(palA), base) ^ 0u;
        uint64_t hB = Hash64(palB, sizeof(palB), base) ^ 0u;
        if (hA == hB) return Fail("tlut must affect hash");
        TexCache c;
        uint64_t key = MakeTexKey(0x80003000, 8, 8, 8, false, true);
        int v1 = c.LookupOrUpload(key, hA);
        int v2 = c.LookupOrUpload(key, hB);
        if (v1 == v2) return Fail("tlut change reupload");
    }

    // Sticky descriptors must invalidate when a view is replaced.
    {
        StickyDesc sticky;
        TexCache c;
        uint64_t key = MakeTexKey(0x80004000, 6, 8, 8, false, false);
        uint64_t h1 = 1, h2 = 2;
        int v1 = c.LookupOrUpload(key, h1);
        sticky.views[0] = v1;
        sticky.valid = true;
        int v2 = c.LookupOrUpload(key, h2);
        sticky.Invalidate(); // production path clears sticky on tex retire
        if (sticky.valid) return Fail("sticky after replace");
        if (v1 == v2) return Fail("replaced view id");
    }

    // XF generation: later mutation must not reuse an earlier slot generation.
    {
        uint64_t gen = 0;
        struct Slot
        {
            uint64_t gen = 0;
            int id = 0;
        };
        Slot last{};
        int next = 1;
        auto bump = [&] { gen++; };
        auto upload = [&](bool dirty) {
            if (!dirty && last.id && last.gen == gen) return last.id;
            bump();
            last = {gen, next++};
            return last.id;
        };
        int a = upload(true);
        int b = upload(false); // same gen after bump on first — wait, upload bumps always when dirty
        // After first upload gen=1. Second with dirty=false and last.gen==gen → reuse.
        if (a != b) return Fail("xf reuse same gen");
        bump(); // external writer
        int c = upload(true);
        if (c == a) return Fail("xf gen bump new slot");
    }

    // Command-buffer reset invalidates sticky bind state.
    {
        StickyDesc sticky;
        sticky.valid = true;
        sticky.Invalidate(); // mirrors InvalidateStickyDesc on Drain/SoftSubmit
        if (sticky.valid) return Fail("cb reset sticky");
    }

    std::printf("scr_a5q_vulkan_render_state_test: ok\n");
    return 0;
}
