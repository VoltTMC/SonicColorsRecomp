// A165: sticky VS skip when XF mem gen matches last FillVS.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool StickyVsSkip(bool enabled, bool valid, uint64_t lastGen, uint64_t curGen)
{
    return enabled && valid && lastGen == curGen;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    if (!StickyVsSkip(true, true, 9, 9)) return Fail("gen hit");
    if (StickyVsSkip(true, true, 9, 10)) return Fail("gen miss");
    if (StickyVsSkip(true, false, 9, 9)) return Fail("cold");
    if (StickyVsSkip(false, true, 9, 9)) return Fail("disabled");

    std::printf("scr_a165_sticky_vs_skip_test OK\n");
    return 0;
}
