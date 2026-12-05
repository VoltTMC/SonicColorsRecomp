// A107: Imm XF identical OnXF skip + typed/FIFO flush policy contracts.
#include <cstdio>
#include <cstdint>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrored from EnsureFlags():
// SCR_A107_XF_IMM_IDENTICAL_SKIP default ON unless env[0]=='0'
// SCR_A104_XF_IMM_FLUSH_SKIP default ON unless env[0]=='0'
static int ParseA107(const char* e) { return (e && e[0] == '0') ? 0 : 1; }
static int ParseA104(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// Model of GX_ApplyXfImmHost skip decisions (A107 early identical short-circuit).
static bool EarlyIdenticalExit(bool identicalSkipEnabled, bool payloadIdentical)
{
    return identicalSkipEnabled && payloadIdentical;
}
static bool ShouldSkipFlush(bool pending, bool flushSkipEnabled, bool earlyExit)
{
    if (earlyExit) return true; // flush not entered
    return !pending && flushSkipEnabled;
}
static bool ShouldSkipOnXf(bool identicalSkipEnabled, bool payloadChanged)
{
    return identicalSkipEnabled && !payloadChanged;
}
static bool DoesWriteWords(bool earlyExit) { return !earlyExit; }

// Typed path uses A107 gate for flush alignment; FIFO uses A104.
static bool TypedFlushSkipEnabled(bool a107, bool a104)
{
    (void)a104;
    return a107; // A107 on ⇒ typed shares A104 empty-flush policy
}
static bool FifoFlushSkipEnabled(bool a104) { return a104; }

int main()
{
    if (ParseA107(nullptr) != 1) return Fail("a107 default on");
    if (ParseA107("0") != 0) return Fail("a107 off");
    if (ParseA107("1") != 1) return Fail("a107 on");
    if (ParseA104(nullptr) != 1) return Fail("a104 still default on");

    // FIFO: A104 flush skip, A107 identical OnXF / early exit.
    if (!ShouldSkipFlush(false, FifoFlushSkipEnabled(true), false)) return Fail("fifo empty flush skip");
    if (ShouldSkipFlush(true, FifoFlushSkipEnabled(true), false)) return Fail("fifo pending must flush");
    if (!ShouldSkipOnXf(true, false)) return Fail("identical skips OnXF");
    if (ShouldSkipOnXf(true, true)) return Fail("changed must OnXF");
    if (ShouldSkipOnXf(false, false)) return Fail("a107 off never skips OnXF");

    // Typed: A107 off ⇒ always flush (legacy); A107 on ⇒ empty skip.
    if (ShouldSkipFlush(false, TypedFlushSkipEnabled(false, true), false))
        return Fail("typed legacy always flush");
    if (!ShouldSkipFlush(false, TypedFlushSkipEnabled(true, true), false))
        return Fail("typed a107 empty flush skip");

    // Distinct payloads must not reuse prior OnXF skip.
    if (ShouldSkipOnXf(true, true)) return Fail("distinct payload");

    // Early identical: no Flush, no WriteWords, no OnXF — less work than legacy.
    if (!EarlyIdenticalExit(true, true)) return Fail("early identical exit");
    if (EarlyIdenticalExit(true, false)) return Fail("changed no early exit");
    if (EarlyIdenticalExit(false, true)) return Fail("a107 off no early exit");
    if (DoesWriteWords(EarlyIdenticalExit(true, true))) return Fail("identical skips WriteWords");
    if (!DoesWriteWords(EarlyIdenticalExit(true, false))) return Fail("changed still WriteWords");
    if (!(ShouldSkipOnXf(true, false) && ShouldSkipFlush(true, true, true) &&
          !DoesWriteWords(true)))
        return Fail("identical path does less work than mutate");

    std::printf("scr_a107_xf_imm_identical_skip_test OK\n");
    return 0;
}
