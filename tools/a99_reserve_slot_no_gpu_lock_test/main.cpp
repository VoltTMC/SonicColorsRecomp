// A99: ReserveSlot must not hold s_gpuLock while waiting for typed space.
#include <cstdint>
#include <cstdio>

static bool s_gpuLockHeld = false;
static bool s_gpuDrained = false;
static uint32_t s_typedDepth = 4;
static const uint32_t kCap = 4;

static void DrainIfUnlocked()
{
    if (!s_gpuLockHeld && s_typedDepth >= kCap)
    {
        s_typedDepth = 0;
        s_gpuDrained = true;
    }
}

static bool ReserveOld()
{
    // Pre-A99: SyncGPU-style take lock while full.
    s_gpuLockHeld = true;
    DrainIfUnlocked(); // cannot drain
    if (s_typedDepth >= kCap)
    {
        // deadlock shape: lock held, queue full, GPU cannot drain
        s_gpuLockHeld = false;
        return false;
    }
    s_gpuLockHeld = false;
    return true;
}

static bool ReserveNew()
{
    for (int i = 0; i < 8; i++)
    {
        if (s_typedDepth < kCap) return true;
        // Wake only — no lock.
        DrainIfUnlocked();
    }
    return s_typedDepth < kCap;
}

static int Fail(const char* m)
{
    std::printf("fail: %s depth=%u drained=%d\n", m, s_typedDepth, (int)s_gpuDrained);
    return 1;
}

int main()
{
    s_typedDepth = kCap;
    s_gpuDrained = false;
    if (ReserveOld()) return Fail("old should fail while lock blocks drain");
    if (s_gpuDrained) return Fail("old must not drain under lock");

    s_typedDepth = kCap;
    s_gpuDrained = false;
    s_gpuLockHeld = false;
    if (!ReserveNew()) return Fail("new must allow GPU drain without lock");
    if (!s_gpuDrained) return Fail("new should drain");

    std::printf("scr_a99_reserve_slot_no_gpu_lock_test OK\n");
    return 0;
}
