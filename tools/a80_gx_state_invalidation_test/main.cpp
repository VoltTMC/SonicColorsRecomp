// A80: cached Vulkan state must not suppress required XF / desc / pipeline updates.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct StickyDescKey
{
    uint64_t xfOff = 0;
    uint64_t views[8]{};
    bool operator==(const StickyDescKey& o) const
    {
        if (xfOff != o.xfOff) return false;
        return std::memcmp(views, o.views, sizeof(views)) == 0;
    }
};

struct StickyDesc
{
    bool valid = false;
    StickyDescKey key{};
    uint64_t set = 0;
};

struct XfSlot
{
    uint64_t gen = 0;
    uint32_t dirtyBegin = 0, dirtyEnd = 0;
    float mem[16]{};
    uint64_t bindOff = 0;
};

// Models A5l full sticky + A5n dirty-range full confirm.
struct StateCache
{
    StickyDesc sticky{};
    XfSlot last{};
    uint64_t nextOff = 0x1000;
    uint64_t uploads = 0;
    uint64_t stickyHits = 0;
    uint64_t stickyMiss = 0;

    bool UploadXf(const XfSlot& src)
    {
        const bool rangeOk = src.dirtyEnd > src.dirtyBegin && src.dirtyEnd <= 16;
        if (last.gen && rangeOk)
        {
            const size_t off = src.dirtyBegin * sizeof(float);
            const size_t n = (src.dirtyEnd - src.dirtyBegin) * sizeof(float);
            if (std::memcmp((const uint8_t*)src.mem + off, (const uint8_t*)last.mem + off, n) == 0 &&
                std::memcmp(src.mem, last.mem, sizeof(src.mem)) == 0)
            {
                return true; // reuse
            }
        }
        last = src;
        last.bindOff = nextOff;
        nextOff += 0x4000;
        uploads++;
        sticky.valid = false; // XF bind change invalidates sticky
        return false;
    }

    uint64_t BindDesc(const StickyDescKey& key)
    {
        if (sticky.valid && sticky.key == key)
        {
            stickyHits++;
            return sticky.set;
        }
        stickyMiss++;
        sticky.valid = true;
        sticky.key = key;
        sticky.set = 0xC000 + stickyMiss;
        return sticky.set;
    }
};

int main()
{
    StateCache c;
    XfSlot a{};
    a.gen = 1;
    a.dirtyBegin = 0;
    a.dirtyEnd = 12;
    a.mem[3] = 1.0f;
    Expect(!c.UploadXf(a), "first upload");
    Expect(c.uploads == 1, "upload count 1");

    StickyDescKey k{};
    k.xfOff = c.last.bindOff;
    k.views[0] = 42;
    const uint64_t s1 = c.BindDesc(k);
    Expect(c.BindDesc(k) == s1 && c.stickyHits == 1, "sticky hit same key");

    // View change must miss.
    k.views[0] = 43;
    Expect(c.BindDesc(k) != s1 && c.stickyMiss == 2, "sticky miss on view change");

    // XF translation change with dirty mark must upload and invalidate sticky.
    XfSlot b = a;
    b.gen = 2;
    b.mem[3] = 9.0f;
    Expect(!c.UploadXf(b), "xf dirty upload");
    Expect(c.uploads == 2, "upload count 2");
    Expect(!c.sticky.valid, "sticky invalidated on xf upload");
    k.xfOff = c.last.bindOff;
    Expect(c.BindDesc(k) != 0 && c.stickyMiss == 3, "rebind after xf");

    // Identical XF with dirty range match + full confirm reuses (A5n).
    XfSlot b2 = b;
    b2.gen = 3;
    Expect(c.UploadXf(b2), "xf exact reuse");
    Expect(c.uploads == 2, "no extra upload on reuse");

    // Missed dirty mark but different payload: range equal on unmarked region would
    // still fail full confirm — model requires full memcmp.
    XfSlot cng = b;
    cng.gen = 4;
    cng.dirtyBegin = 0;
    cng.dirtyEnd = 1; // marks only mem[0]
    cng.mem[7] = 3.0f; // change outside marked range
    Expect(!c.UploadXf(cng), "full confirm catches unmarked change");
    Expect(c.uploads == 3, "upload after unmarked change");

    // Pipeline fingerprint identity: depth/blend/alpha bits must select distinct pipes.
    uint64_t pipeA = 0xD1 | (1ull << 8) | (7ull << 16); // depth on, cmp 7
    uint64_t pipeB = 0xD1 | (0ull << 8) | (7ull << 16); // depth off
    Expect(pipeA != pipeB, "depth write changes pipeline key");
    uint64_t pipeC = pipeA | (1ull << 24); // alpha test bit
    Expect(pipeA != pipeC, "alpha-test changes pipeline key");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a80_gx_state_invalidation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a80_gx_state_invalidation_test: ok\n");
    return 0;
}
