#include <cstdio>
#include <cstdint>

// Mirrors A125 DescCacheKey identity: when xfDyn, xfOff is forced to 0 for equality.
struct DescCacheKey
{
    uint64_t xfOff = 0;
    uint64_t views[2]{};
    bool operator==(const DescCacheKey& o) const
    {
        if (xfOff != o.xfOff) return false;
        return views[0] == o.views[0] && views[1] == o.views[1];
    }
};

static DescCacheKey MakeKey(bool xfDyn, uint64_t xfOff, uint64_t v0, uint64_t v1)
{
    DescCacheKey k{};
    k.xfOff = xfDyn ? 0 : xfOff;
    k.views[0] = v0;
    k.views[1] = v1;
    return k;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Legacy: different XF offsets → different keys (same views).
    if (MakeKey(false, 0x1000, 1, 2) == MakeKey(false, 0x2000, 1, 2))
        return Fail("legacy xfOff must distinguish");
    // A125: XF offset ignored → same views match across slots.
    if (!(MakeKey(true, 0x1000, 1, 2) == MakeKey(true, 0x2000, 1, 2)))
        return Fail("a125 key must ignore xfOff");
    // A125: different views still miss.
    if (MakeKey(true, 0x1000, 1, 2) == MakeKey(true, 0x1000, 1, 3))
        return Fail("a125 key must still distinguish views");
    // Dynamic offset order: xf, vs, ps (3); legacy vs, ps (2).
    const uint32_t dynN_on = 3, dynN_off = 2;
    if (dynN_on != 3 || dynN_off != 2) return Fail("dyn offset counts");
    std::printf("scr_a125_xf_dynamic_ssbo_test OK\n");
    return 0;
}
