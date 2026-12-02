#pragma once
// A80: guest-frame health for XFB present + watchdog stall recovery diagnostics.
// Classification uses draws-since-clear (not brightness) so legitimate dark fades remain valid.

#include <cstdint>

enum class A80FrameClass : uint8_t
{
    None = 0,
    Content,   // ≥1 draw since last EFB colour clear
    ClearOnly, // XFB after clear with zero draws (may be incomplete or intentional blank)
};

struct A80FrameHealthStats
{
    uint64_t xfbTotal = 0;
    uint64_t contentFrames = 0;
    uint64_t clearOnlyFrames = 0;
    uint64_t invalidFrames = 0;   // clear-only immediately after content (suspicious)
    uint64_t staleFrames = 0;     // watchdog observed no new XFB
    uint64_t watchdogTriggers = 0;
    uint64_t recoveryAttempts = 0;
    uint64_t recoverySuccess = 0; // new content XFB after a stall
    uint64_t lastGoodXfb = 0;
    uint64_t lastXfb = 0;
    A80FrameClass lastClass = A80FrameClass::None;
    A80FrameClass lastGoodClass = A80FrameClass::None;
    uint32_t lastDrawsSinceClear = 0;
    uint32_t lastClearsSinceXfb = 0;
    bool stalled = false;
    bool holdLastGood = false; // present path should blit last-good instead of clear-only
};

void A80_OnEfbClear(bool clearColor);
void A80_OnDraw();
// Called once per successful XFB present with draws recorded for that XFB interval.
void A80_OnXfbPresented(uint64_t xfbIndex, uint32_t drawsThisXfb);
// Watchdog: no new g_framesPresented since last sample.
void A80_OnWatchdogStall(uint64_t lastPresentedXfb);
void A80_OnWatchdogProgress(uint64_t presentedXfb);

A80FrameHealthStats A80_Stats();
bool A80_ShouldHoldLastGood();
void A80_ClearHoldLastGood();

const char* A80_FrameClassName(A80FrameClass c);
