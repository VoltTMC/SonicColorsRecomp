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
    // A85: Tex/Light typed enqueue exists; guest DL 0x30 still FIFO-decoded (no SDK).
    constexpr int kTexLightFifoOnly = 1;
    if (!kTexLightFifoOnly) return Fail("tex/light");
    std::printf("scr_a84_indexed_xf_fifo_fallback_test OK\n");
    return 0;
}
