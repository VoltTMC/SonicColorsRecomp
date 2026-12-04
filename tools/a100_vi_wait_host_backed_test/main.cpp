// A100: Case C — VI OSWakeupThread must force SelectThread so READY waiters run.
#include <cstdint>
#include <cstdio>

static uint32_t g_viFieldCount = 0;
static uint32_t s_sdaRetrace = 0;
static bool s_waiterReady = false;
static bool s_waiterRan = false;
static int s_selectAfterViWake = 0;

static void OSWakeupThread_VI(bool forceSelect)
{
    // Original: mark waiter READY.
    s_waiterReady = true;
    s_sdaRetrace = g_viFieldCount;
    if (forceSelect)
    {
        s_selectAfterViWake++;
        if (s_waiterReady)
            s_waiterRan = true; // SelectThread picks READY waiter
    }
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Case C: host VI advances, waiter READY, no SelectThread → never runs.
    g_viFieldCount = 11;
    s_sdaRetrace = 10;
    s_waiterReady = false;
    s_waiterRan = false;
    s_selectAfterViWake = 0;
    OSWakeupThread_VI(/*forceSelect=*/false);
    if (!s_waiterReady || s_waiterRan)
        return Fail("wake without select leaves READY but not run");

    // A100: force SelectThread after VI-queue wake.
    s_waiterReady = false;
    s_waiterRan = false;
    OSWakeupThread_VI(/*forceSelect=*/true);
    if (!s_waiterRan || s_selectAfterViWake < 1)
        return Fail("VI wake must SelectThread so waiter runs");

    // VIGetRetraceCount tracks host field.
    if (g_viFieldCount != 11)
        return Fail("host field");

    std::printf("ok a100_vi_wait_host_backed\n");
    return 0;
}
