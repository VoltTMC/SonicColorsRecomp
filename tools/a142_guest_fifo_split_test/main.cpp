// A142: guest-gap split. FIFO prof is off unless the env is set.
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ProfOn(const char* e) { return (e && e[0] && e[0] != '0') ? 1 : 0; }

// gap CPU is the guest thread. FIFO and typed enqueue are subsets, not extra.
static bool SplitFits(double gapCpu, double fifo, double typed)
{
    return gapCpu + 0.05 >= fifo + typed && fifo >= 0 && typed >= 0;
}

int main()
{
    if (ProfOn(nullptr) != 0) return Fail("default");
    if (ProfOn("0") != 0) return Fail("off");
    if (ProfOn("1") != 1) return Fail("on");
    // Measured a2g outdoor shape: ~45 ms gap CPU, ~3 ms FIFO, ~0.5 ms typed.
    if (!SplitFits(45.0, 3.2, 0.5)) return Fail("split");
    if (SplitFits(1.0, 3.0, 0.0)) return Fail("fifo cannot exceed gap");
    std::printf("scr_a142_guest_fifo_split_test OK\n");
    return 0;
}
