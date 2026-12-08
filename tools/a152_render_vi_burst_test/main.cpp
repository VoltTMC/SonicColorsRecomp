#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Default off; only explicit non-zero enables (matches hle_os.cpp).
static int ParseOptIn(const char* e) { return (e && e[0] && e[0] != '0') ? 1 : 0; }

static bool IsRenderViWaitLr(uint32_t lr)
{
    return lr == 0x8063A4E8u || lr == 0x8063A218u;
}

static bool ShouldSkipSleep(uint32_t draws) { return draws >= 800; }

// Mirror of the XFB-armed synthetic budget in hle_os.cpp.
static uint32_t ArmSynthBudget(uint64_t xfb, uint64_t* armXfb, uint32_t* left)
{
    if (xfb != *armXfb)
    {
        *armXfb = xfb;
        *left = 2;
    }
    return *left;
}

int main()
{
    if (ParseOptIn(nullptr) != 0) return Fail("a152 default off");
    if (ParseOptIn("0") != 0) return Fail("a152=0");
    if (ParseOptIn("1") != 1) return Fail("a152=1");

    if (!IsRenderViWaitLr(0x8063A4E8u)) return Fail("lr 8063A4E8");
    if (!IsRenderViWaitLr(0x8063A218u)) return Fail("lr 8063A218");
    if (IsRenderViWaitLr(0x8063A450u)) return Fail("8063A450 not in skip set");
    if (IsRenderViWaitLr(0x800127D0u)) return Fail("FrameLoopWait not render");

    if (!ShouldSkipSleep(800)) return Fail("skip@800");
    if (!ShouldSkipSleep(2500)) return Fail("skip@2500");
    if (ShouldSkipSleep(799)) return Fail("no skip light");

    uint64_t arm = ~0ull;
    uint32_t left = 0;
    if (ArmSynthBudget(10, &arm, &left) != 2) return Fail("arm@xfb");
    left--;
    if (ArmSynthBudget(10, &arm, &left) != 1) return Fail("same xfb keeps budget");
    if (ArmSynthBudget(11, &arm, &left) != 2) return Fail("new xfb rearms");

    std::printf("scr_a152_render_vi_burst_test OK\n");
    return 0;
}
