// A135: Present WaitLastSubmit defer invariants (unit-level policy checks).
#include <cstdio>
#include <cstdint>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrors A135 policy: defer end wait unless dump/timestamps require GPU done now.
static bool NeedEndWait(bool deferOn, bool a7yDumpEnv, bool gpuTsPending)
{
    return !deferOn || a7yDumpEnv || gpuTsPending;
}

// Same-queue ordering: next draw submit after present submit is enough for EFB lifetime;
// presentCmd reset still requires a CPU wait before reuse.
static bool PresentCmdResetRequiresWait(bool previousPresentInFlight) { return previousPresentInFlight; }

int main()
{
    if (NeedEndWait(true, false, false)) return Fail("defer should skip end wait");
    if (!NeedEndWait(false, false, false)) return Fail("defer off needs end wait");
    if (!NeedEndWait(true, true, false)) return Fail("A7y dump forces end wait");
    if (!NeedEndWait(true, false, true)) return Fail("GPU_TS pending forces end wait");
    if (!PresentCmdResetRequiresWait(true)) return Fail("in-flight present CB needs entry wait");
    if (PresentCmdResetRequiresWait(false)) return Fail("idle present CB needs no wait");

    // Ownership: unfinished present cannot be recycled as a reset CB.
    bool cbInFlight = true;
    if (!PresentCmdResetRequiresWait(cbInFlight)) return Fail("recycle unfinished present");
    cbInFlight = false; // after WaitLastSubmit
    if (PresentCmdResetRequiresWait(cbInFlight)) return Fail("completed present still blocked");

    std::printf("scr_a135_present_wait_defer_test OK\n");
    return 0;
}
