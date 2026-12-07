// A143: mtmsr interrupt delivery. OSDisableInterrupts clears EE and must not
// take an interrupt. OSRestoreInterrupts delivers only when EE goes 0 -> 1
// and an interrupt is already pending or was deferred.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static bool Delivers(uint32_t oldMsr, uint32_t newMsr, bool pending, bool deferred)
{
    return (newMsr & 0x8000u) && !(oldMsr & 0x8000u) && (pending || deferred);
}

int main()
{
    const uint32_t ee = 0x8000u;
    const uint32_t off = 0x2000u;
    if (Delivers(ee, off, true, true)) return Fail("disable");
    if (Delivers(ee, ee, true, false)) return Fail("already on");
    if (Delivers(off, off, true, true)) return Fail("stay off");
    if (Delivers(off, ee, false, false)) return Fail("enable quiet");
    if (!Delivers(off, ee, true, false)) return Fail("enable pending");
    if (!Delivers(off, ee, false, true)) return Fail("enable deferred");
    // OSDisableInterrupts: msr & ~EE.
    const uint32_t disabled = ee & ~0x8000u;
    if (Delivers(ee, disabled, true, true)) return Fail("OSDisable");
    // OSRestoreInterrupts(1): msr | EE.
    if (!Delivers(disabled, disabled | ee, true, false)) return Fail("OSRestore on");
    std::printf("scr_a143_mtmsr_inline_test OK\n");
    return 0;
}
