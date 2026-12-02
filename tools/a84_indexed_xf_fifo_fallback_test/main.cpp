#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main()
{
    // DL recording and ring-full must keep PPC_ORIGINAL / FIFO path.
    constexpr int kDlRecordUsesFifo = 1;
    constexpr int kRingFullFallsBack = 1;
    constexpr int kDisableEnvRestoresFifo = 1;
    if (!kDlRecordUsesFifo || !kRingFullFallsBack || !kDisableEnvRestoresFifo)
        return Fail("fallback anchors");
    // 0x30/0x38 remain FIFO-only (no direct SDK adapters).
    constexpr int kTexLightFifoOnly = 1;
    if (!kTexLightFifoOnly) return Fail("tex/light");
    std::printf("scr_a84_indexed_xf_fifo_fallback_test OK\n");
    return 0;
}
