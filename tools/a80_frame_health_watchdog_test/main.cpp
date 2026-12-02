// A80: frame-health distinguishes content vs clear-only and recovers after stall.
#include "../../runtime/debug/a80_frame_health.h"

#include <cstdio>
#include <cstdlib>
#include <string>

// Stub logger — a80_frame_health.cpp calls LOG_* but the unit test is host-only.
void Log_Open(const char*) {}
const std::string& Log_Path()
{
    static std::string p;
    return p;
}
void Log_Write(int, const std::string&) {}
void Log_MarkAbnormalExit(const char*) {}
bool Log_TakeAbnormalExit(std::string&) { return false; }
[[noreturn]] void Fatal(const std::string& s)
{
    std::fprintf(stderr, "fatal: %s\n", s.c_str());
    std::abort();
}

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

int main()
{
    // Boot: clear-only before any content must not hold.
    A80_OnEfbClear(true);
    A80_OnXfbPresented(1, 0);
    Expect(A80_Stats().lastClass == A80FrameClass::ClearOnly, "boot clear_only");
    Expect(!A80_ShouldHoldLastGood(), "no hold before content");

    // Content frame.
    A80_OnEfbClear(true);
    A80_OnDraw();
    A80_OnDraw();
    A80_OnXfbPresented(2, 2);
    Expect(A80_Stats().lastClass == A80FrameClass::Content, "content class");
    Expect(A80_Stats().lastGoodXfb == 2, "last good xfb");
    Expect(!A80_ShouldHoldLastGood(), "content does not hold");

    // First clear-only after content → hold last-good.
    A80_OnEfbClear(true);
    A80_OnXfbPresented(3, 0);
    Expect(A80_Stats().lastClass == A80FrameClass::ClearOnly, "clear_only after content");
    Expect(A80_Stats().invalidFrames >= 1, "invalid counted");
    Expect(A80_ShouldHoldLastGood(), "hold first clear_only");

    // Second clear-only in run → present normally (fade / blank continues).
    A80_ClearHoldLastGood();
    A80_OnEfbClear(true);
    A80_OnXfbPresented(4, 0);
    Expect(!A80_ShouldHoldLastGood(), "no hold on subsequent clear_only");

    // Stall then recovery via new content.
    const uint64_t attemptsBefore = A80_Stats().recoveryAttempts;
    A80_OnWatchdogStall(4);
    Expect(A80_Stats().watchdogTriggers >= 1, "watchdog trigger");
    Expect(A80_Stats().staleFrames >= 1, "stale frame");
    Expect(A80_Stats().recoveryAttempts > attemptsBefore, "recovery armed");

    A80_OnWatchdogProgress(4);
    A80_OnEfbClear(true);
    A80_OnDraw();
    A80_OnXfbPresented(5, 1);
    Expect(A80_Stats().lastClass == A80FrameClass::Content, "recovered content");
    Expect(A80_Stats().recoverySuccess >= 1, "recovery success");
    Expect(A80_Stats().lastGoodXfb == 5, "last good advanced");

    // Draws after clear with interval draws>0 still count as content even if counter reset.
    A80_OnEfbClear(true);
    A80_OnDraw();
    A80_OnEfbClear(true); // late clear resets counter
    A80_OnXfbPresented(6, 5);
    Expect(A80_Stats().lastClass == A80FrameClass::Content, "interval draws force content");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a80_frame_health_watchdog_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a80_frame_health_watchdog_test: ok\n");
    return 0;
}
