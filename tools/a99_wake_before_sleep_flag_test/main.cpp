// A99: notification before consumer stores gpuSleeping must not be lost.
#include <cstdint>
#include <cstdio>

static bool s_gpuSleeping = false;
static bool s_event = false;
static size_t s_ringW = 0, s_ringR = 0;
static bool s_typedReady = false;

static void WakeOld()
{
    if (s_gpuSleeping) s_event = true;
}

static void WakeNew()
{
    s_event = true; // unconditional
}

static bool ConsumerSleepOld()
{
    if (s_ringW != s_ringR || s_typedReady) return false;
    s_gpuSleeping = true;
    if (s_ringW != s_ringR) return false;
    // Lost wake: producer called WakeOld while sleeping was still false.
    if (!s_event) return true; // sleeping with no event — softlock until timeout
    s_event = false;
    return false;
}

static bool ConsumerSleepNew()
{
    if (s_ringW != s_ringR || s_typedReady) return false;
    s_gpuSleeping = true;
    // Recheck after publishing sleep flag (ring + typed).
    if (s_ringW != s_ringR || s_typedReady)
    {
        s_gpuSleeping = false;
        return false;
    }
    if (s_event)
    {
        s_event = false;
        s_gpuSleeping = false;
        return false;
    }
    return true; // genuine idle wait
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Interleaving: check empty → producer publishes typed+wake → store sleeping → wait.
    s_ringW = s_ringR = 0;
    s_typedReady = false;
    s_gpuSleeping = false;
    s_event = false;

    // Producer publishes typed-ready and wakes before sleeping flag is stored.
    s_typedReady = true;
    WakeOld();
    if (ConsumerSleepOld())
        ; // old: may sleep without seeing wake (event false) even though typed ready
    // Force the lost-wake shape for the old gated wake:
    s_typedReady = false; // consumer already passed typed check in a tighter race
    s_gpuSleeping = false;
    s_event = false;
    WakeOld(); // sleeping still false → drop
    s_gpuSleeping = true;
    if (s_event) return Fail("old wake should have been dropped");
    // Stuck until timeout.

    s_gpuSleeping = false;
    s_event = false;
    s_typedReady = false;
    WakeNew(); // unconditional — event stays set
    s_gpuSleeping = true;
    if (!s_event) return Fail("new wake must stick");
    if (ConsumerSleepNew()) return Fail("new must observe pending event and not idle-softlock");

    // Genuine idle still sleeps.
    s_event = false;
    s_typedReady = false;
    s_ringW = s_ringR = 0;
    s_gpuSleeping = false;
    if (!ConsumerSleepNew()) return Fail("genuine idle should wait");

    std::printf("scr_a99_wake_before_sleep_flag_test OK\n");
    return 0;
}
