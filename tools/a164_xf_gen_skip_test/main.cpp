// A164: XF gen-skip eligibility + SealXf reuse clears dirty.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool XfGenSkip(bool enabled, bool uploaded, bool dirty, uint64_t pktGen, uint64_t lastGen)
{
    return enabled && uploaded && dirty && pktGen != 0 && pktGen == lastGen;
}

static void SealXfReuseClearDirty(bool reuseHit, bool& dirty, uint32_t& begin, uint32_t& end)
{
    if (!reuseHit) return;
    dirty = false;
    begin = 0;
    end = 0;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    if (!XfGenSkip(true, true, true, 42, 42)) return Fail("gen hit");
    if (XfGenSkip(true, true, true, 42, 41)) return Fail("gen miss");
    if (XfGenSkip(true, false, true, 42, 42)) return Fail("not uploaded");
    if (XfGenSkip(true, true, false, 42, 42)) return Fail("not dirty");
    if (XfGenSkip(true, true, true, 0, 0)) return Fail("gen zero");
    if (XfGenSkip(false, true, true, 42, 42)) return Fail("disabled");

    bool dirty = true;
    uint32_t b = 3, e = 9;
    SealXfReuseClearDirty(true, dirty, b, e);
    if (dirty || b || e) return Fail("reuse clear dirty");
    dirty = true;
    b = 1;
    e = 2;
    SealXfReuseClearDirty(false, dirty, b, e);
    if (!dirty || b != 1 || e != 2) return Fail("reuse miss keeps dirty");

    std::printf("scr_a164_xf_gen_skip_test OK\n");
    return 0;
}
