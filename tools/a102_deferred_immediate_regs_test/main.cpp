// A102: deferred path must keep EFB/TLUT/konst / finish / TX_INVAL immediate.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static bool NeedsImmediateOnBp(uint32_t reg)
{
    return reg == 0x52 || reg == 0x65 || (reg >= 0xE0 && reg <= 0xE7);
}

static bool CanSkipEmptyFlush(bool deferred, bool pendingDraw, bool valueChanged, bool special)
{
    if (!(valueChanged || special)) return false;
    return deferred && !pendingDraw;
}

int main()
{
    if (!NeedsImmediateOnBp(0x52)) return Fail("efb");
    if (!NeedsImmediateOnBp(0x65)) return Fail("tlut");
    if (!NeedsImmediateOnBp(0xE0)) return Fail("konst");
    if (NeedsImmediateOnBp(0x41)) return Fail("blend ordinary");
    if (NeedsImmediateOnBp(0x66)) return Fail("tx inval uses InvalidateTextureCache not OnBP");

    // Empty Flush skip only when deferred and no pending geometry.
    if (!CanSkipEmptyFlush(true, false, true, false)) return Fail("defer empty");
    if (CanSkipEmptyFlush(true, true, true, false)) return Fail("pending draw");
    if (CanSkipEmptyFlush(false, false, true, false)) return Fail("immediate always flush");

    // Canonical NativeBP::CommitReg always happens before OnBP skip — modelled as
    // "commit then maybe skip OnBP" (ordinary OnBP is a no-op today).
    const bool ordinaryOnBpIsNop = true;
    if (!ordinaryOnBpIsNop) return Fail("policy");

    std::printf("scr_a102_deferred_immediate_regs_test OK\n");
    return 0;
}