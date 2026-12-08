// A166: sticky FillPS skip when TEV/konst/fog/tex-dim fingerprint matches.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool StickyPsSkip(bool enabled, bool valid, uint64_t lastFp, uint64_t curFp)
{
    return enabled && valid && lastFp == curFp;
}

static uint64_t MixFp(uint64_t h, uint32_t v)
{
    h ^= v;
    h *= 0x100000001b3ull;
    return h;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    uint64_t a = 0xcbf29ce484222325ull;
    a = MixFp(a, 0xE0u);
    a = MixFp(a, 42u);
    uint64_t b = 0xcbf29ce484222325ull;
    b = MixFp(b, 0xE0u);
    b = MixFp(b, 42u);
    if (a != b) return Fail("fp stable");
    b = MixFp(b, 1u);
    if (a == b) return Fail("fp diverge");

    if (!StickyPsSkip(true, true, a, a)) return Fail("fp hit");
    if (StickyPsSkip(true, true, a, b)) return Fail("fp miss");
    if (StickyPsSkip(true, false, a, a)) return Fail("cold");
    if (StickyPsSkip(false, true, a, a)) return Fail("disabled");

    std::printf("scr_a166_sticky_ps_skip_test OK\n");
    return 0;
}
