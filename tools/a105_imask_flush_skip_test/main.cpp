// A105: IND_IMASK flush-skip must require shadow validity AND value match.
#include <cstdint>
#include <cstdio>

static bool IndImaskFlushCanSkip(bool skipEnabled, bool shadowValid, uint32_t nativeVal,
                                 uint32_t guestWord)
{
    if (!skipEnabled) return false;
    if (!shadowValid) return false;
    return nativeVal == (guestWord & 0xFFFFFFu);
}

static int Fail(const char* msg)
{
    std::printf("scr_a105_imask_flush_skip_test FAIL: %s\n", msg);
    return 1;
}

int main()
{
    // Valid + identical → skip.
    if (!IndImaskFlushCanSkip(true, true, 0x0F000001u & 0xFFFFFF, 0x0F000001u))
        return Fail("identical should skip");
    // Valid + mismatched guest word → must emit (pre-A105 bug skipped here).
    if (IndImaskFlushCanSkip(true, true, 0x000001u, 0x0F000002u))
        return Fail("mismatched guest must not skip");
    // Invalid shadow → emit.
    if (IndImaskFlushCanSkip(true, false, 0x1u, 0x0F000001u))
        return Fail("invalid shadow must not skip");
    // Kill switch → never skip.
    if (IndImaskFlushCanSkip(false, true, 0x1u, 0x0F000001u))
        return Fail("skip disabled must not skip");
    // High byte of guest word ignored in compare (NativeBP stores 24-bit).
    if (!IndImaskFlushCanSkip(true, true, 0xAAu, 0x0F0000AAu))
        return Fail("24-bit compare");

    std::printf("scr_a105_imask_flush_skip_test OK\n");
    return 0;
}
