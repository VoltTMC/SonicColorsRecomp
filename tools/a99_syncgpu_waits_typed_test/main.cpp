// A99: GX_SyncGPU must wait for typed pending, not only ringR==localW.
#include <cstdint>
#include <cstdio>

static size_t s_localW = 100, s_ringR = 100;
static uint32_t s_typedPending = 1;
static int s_wake = 0;
static int s_drainCalls = 0;

static void FakeGpuOnWake()
{
    s_drainCalls++;
    // Empty-ring A99 drain.
    if (s_ringR == s_localW && s_typedPending)
        s_typedPending = 0;
}

static bool SyncGpuOld()
{
    // Pre-A99: return when ring caught up.
    s_wake++;
    FakeGpuOnWake(); // may drain, but old Sync doesn't wait for it
    return s_ringR == s_localW;
}

static bool SyncGpuNew()
{
    for (;;)
    {
        s_wake++;
        FakeGpuOnWake();
        if (s_ringR == s_localW && s_typedPending == 0) return true;
        if (s_wake > 8) return false;
    }
}

static int Fail(const char* m)
{
    std::printf("fail: %s pending=%u drains=%d\n", m, s_typedPending, s_drainCalls);
    return 1;
}

int main()
{
    s_localW = s_ringR = 100;
    s_typedPending = 1;
    s_wake = 0;
    s_drainCalls = 0;

    if (!SyncGpuOld()) return Fail("old should see ring caught up");
    // Old Sync returns even if the first wake drained — model the race where
    // Sync checks typed-unaware predicate before drain runs:
    s_typedPending = 1;
    s_drainCalls = 0;
    s_wake = 0;
    const bool oldDone = (s_ringR == s_localW); // SyncGpuOld predicate only
    if (!oldDone || s_typedPending != 1) return Fail("setup");
    // Guest believes synced while typed PE finish still pending.
    if (s_typedPending != 1) return Fail("old leaves typed pending");

    s_wake = 0;
    s_drainCalls = 0;
    if (!SyncGpuNew()) return Fail("new sync timed out");
    if (s_typedPending != 0) return Fail("new must wait until typed empty");
    if (s_drainCalls < 1) return Fail("new must wake gpu");

    std::printf("scr_a99_syncgpu_waits_typed_test OK\n");
    return 0;
}
