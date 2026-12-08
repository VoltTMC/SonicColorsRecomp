#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Default off; only explicit non-zero enables (matches hle_os.cpp).
static int ParseOptIn(const char* e) { return (e && e[0] && e[0] != '0') ? 1 : 0; }

static bool IsGxWorkerSelfSuspendLr(uint32_t lr) { return lr == 0x8063A5C8u; }

static bool ShouldSkip(uint32_t draws, uint32_t lr)
{
    return IsGxWorkerSelfSuspendLr(lr) && draws >= 800;
}

// Mirror: re-arm on new XFB; force real after 3 host fields without progress.
static bool ForceReal(uint64_t xfb, uint32_t vi, uint64_t* armXfb, uint32_t* viAtArm)
{
    if (xfb != *armXfb)
    {
        *armXfb = xfb;
        *viAtArm = vi;
    }
    return (uint32_t)(vi - *viAtArm) >= 3u;
}

int main()
{
    if (ParseOptIn(nullptr) != 0) return Fail("a153 default off");
    if (ParseOptIn("0") != 0) return Fail("a153=0");
    if (ParseOptIn("1") != 1) return Fail("a153=1");

    if (!IsGxWorkerSelfSuspendLr(0x8063A5C8u)) return Fail("worker lr");
    if (IsGxWorkerSelfSuspendLr(0x80608038u)) return Fail("gx07eb0 not this skip");
    if (IsGxWorkerSelfSuspendLr(0x8063A310u)) return Fail("refcount suspend not worker");
    if (IsGxWorkerSelfSuspendLr(0x803414E0u)) return Fail("cond sleep not suspend");

    if (!ShouldSkip(800, 0x8063A5C8u)) return Fail("skip@800");
    if (!ShouldSkip(2500, 0x8063A5C8u)) return Fail("skip@2500");
    if (ShouldSkip(799, 0x8063A5C8u)) return Fail("no skip light");
    if (ShouldSkip(2500, 0x80608038u)) return Fail("no skip other lr");

    uint64_t arm = ~0ull;
    uint32_t viArm = 0;
    if (ForceReal(10, 100, &arm, &viArm)) return Fail("fresh window");
    if (ForceReal(10, 102, &arm, &viArm)) return Fail("2 fields");
    if (!ForceReal(10, 103, &arm, &viArm)) return Fail("3 fields forces");
    if (ForceReal(11, 200, &arm, &viArm)) return Fail("new xfb rearms");

    auto isKick = [](uint32_t lr) {
        return lr == 0x801269C0u || lr == 0x803441ECu;
    };
    if (!isKick(0x801269C0u) || !isKick(0x803441ECu)) return Fail("kick lrs");
    if (isKick(0x8063A480u)) return Fail("render VI resume not kick");
    if (ParseOptIn(nullptr) != 0) return Fail("burst default off");

    std::printf("scr_a153_gx_suspend_skip_test OK\n");
    return 0;
}
