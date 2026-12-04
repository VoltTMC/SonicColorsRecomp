// A99: GPU must drain typed-ready work when the FIFO ring is empty.
// SkipPipeBytes does not advance ringW; pre-A99 GpuThread slept on ringW==ringR
// and never called DrainReady, stranding Imm/BP/idx cmds (and PE finish).
#include <cstdint>
#include <cstdio>

static size_t s_ringW = 0, s_ringR = 0, s_decodedW = 100;
static uint32_t s_typedW = 0, s_typedR = 0;
static size_t s_afterFifoW[8]{};
static int s_applied = 0;
static bool s_gpuSleeping = false;
static int s_wakeSets = 0;

static bool TypedReady()
{
    if (s_typedR == s_typedW) return false;
    return s_afterFifoW[s_typedR % 8] <= s_decodedW;
}

static void DrainReady()
{
    while (TypedReady())
    {
        s_applied++;
        s_typedR++;
    }
}

// Pre-A99 idle path: sleep whenever the ring is empty.
static void GpuIdleOld()
{
    if (s_ringW == s_ringR)
    {
        s_gpuSleeping = true;
        return;
    }
    DrainReady();
}

// A99 idle path: drain typed-ready before sleeping.
static void GpuIdleNew()
{
    if (s_ringW == s_ringR)
    {
        if (TypedReady())
        {
            DrainReady();
            return;
        }
        s_gpuSleeping = true;
        return;
    }
    DrainReady();
}

static void WakeGpu()
{
    s_wakeSets++;
    // Pre-A99 gated on sleeping — producer can miss the wait window.
}

static int Fail(const char* m)
{
    std::printf("fail: %s (applied=%d sleeping=%d pending=%u)\n", m, s_applied, (int)s_gpuSleeping,
                s_typedW - s_typedR);
    return 1;
}

int main()
{
    // Ring caught up; one typed BP ready at decoded watermark.
    s_ringW = s_ringR = 1000;
    s_decodedW = 1000;
    s_afterFifoW[0] = 1000;
    s_typedW = 1;
    s_typedR = 0;
    s_applied = 0;
    s_gpuSleeping = false;

    GpuIdleOld();
    if (s_applied != 0 || !s_gpuSleeping || (s_typedW - s_typedR) != 1)
        return Fail("old path should strand typed and sleep");

    s_gpuSleeping = false;
    s_applied = 0;
    GpuIdleNew();
    if (s_applied != 1 || s_gpuSleeping || (s_typedW - s_typedR) != 0)
        return Fail("new path must drain typed-ready before sleep");

    // Legitimate idle: nothing pending.
    s_gpuSleeping = false;
    GpuIdleNew();
    if (!s_gpuSleeping) return Fail("empty queues should still allow sleep");

    // Publish-during-check: wake must not depend solely on sleeping flag.
    s_gpuSleeping = false;
    WakeGpu(); // producer path before consumer stores sleeping=1
    if (s_wakeSets < 1) return Fail("wake counter");

    std::printf("scr_a99_typed_ready_empty_ring_drain_test OK\n");
    return 0;
}
