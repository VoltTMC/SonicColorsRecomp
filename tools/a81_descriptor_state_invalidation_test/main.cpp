// A81: sticky descriptor identity must miss on view/XF/generation change and on new CB.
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

struct Key
{
    uint64_t xfOff = 0;
    uint64_t views[8]{};
    uint64_t gen[8]{};
    bool operator==(const Key& o) const
    {
        return xfOff == o.xfOff && std::memcmp(views, o.views, sizeof(views)) == 0 &&
               std::memcmp(gen, o.gen, sizeof(gen)) == 0;
    }
};

struct Sticky
{
    bool valid = false;
    Key key{};
    uint64_t set = 0;
    uint64_t hits = 0, miss = 0;

    void Invalidate() { valid = false; }

    uint64_t Bind(const Key& k)
    {
        if (valid && key == k)
        {
            hits++;
            return set;
        }
        miss++;
        valid = true;
        key = k;
        set = 0xD000 + miss;
        return set;
    }
};

int main()
{
    Sticky s;
    Key k{};
    k.views[0] = 1;
    k.gen[0] = 1;
    const uint64_t a = s.Bind(k);
    Expect(s.Bind(k) == a && s.hits == 1, "identical sticky hit");

    k.views[0] = 2;
    Expect(s.Bind(k) != a && s.miss == 2, "view change miss");

    k.gen[0] = 2;
    Expect(s.Bind(k) != 0 && s.miss == 3, "generation change miss");

    k.xfOff = 0x4000;
    Expect(s.Bind(k) != 0 && s.miss == 4, "xf offset miss");

    const uint64_t before = s.set;
    s.Invalidate(); // new CB / EFB retire / tex replace
    Expect(s.Bind(k) != before && s.miss == 5, "invalidate forces rebind");
    Expect(s.Bind(k) == s.set && s.hits == 2, "repeat hit after rebind");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_descriptor_state_invalidation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_descriptor_state_invalidation_test: ok\n");
    return 0;
}
