#include "a80_frame_health.h"

#include "../log.h"

#include <atomic>
#include <cstdlib>
#include <mutex>

namespace {

std::mutex s_mu;
A80FrameHealthStats s_st{};
std::atomic<uint32_t> s_drawsSinceClear{0};
std::atomic<uint32_t> s_clearsSinceXfb{0};
bool s_hadContent = false;
bool s_diag = false;
bool s_diagInit = false;
bool s_holdLastGood = false;
bool s_heldOnceInClearRun = false;
bool s_stallSeen = false;
uint64_t s_xfbAtStall = 0;

bool DiagOn()
{
    if (!s_diagInit)
    {
        const char* e = std::getenv("SCR_A80_FRAME_DIAG");
        s_diag = e && e[0] && e[0] != '0';
        s_diagInit = true;
        if (s_diag) LOG_INFO("A80: FRAME_DIAG=1 — per-XFB draws-since-clear classification");
    }
    return s_diag;
}

} // namespace

const char* A80_FrameClassName(A80FrameClass c)
{
    switch (c)
    {
    case A80FrameClass::Content: return "content";
    case A80FrameClass::ClearOnly: return "clear_only";
    default: return "none";
    }
}

void A80_OnEfbClear(bool clearColor)
{
    if (!clearColor) return;
    s_drawsSinceClear.store(0, std::memory_order_relaxed);
    s_clearsSinceXfb.fetch_add(1, std::memory_order_relaxed);
}

void A80_OnDraw()
{
    s_drawsSinceClear.fetch_add(1, std::memory_order_relaxed);
}

void A80_OnXfbPresented(uint64_t xfbIndex, uint32_t drawsThisXfb)
{
    const uint32_t sinceClear = s_drawsSinceClear.load(std::memory_order_relaxed);
    const uint32_t clears = s_clearsSinceXfb.exchange(0, std::memory_order_relaxed);

    std::lock_guard lk(s_mu);
    s_st.xfbTotal++;
    s_st.lastXfb = xfbIndex;
    s_st.lastDrawsSinceClear = sinceClear;
    s_st.lastClearsSinceXfb = clears;

    A80FrameClass cls = (sinceClear > 0) ? A80FrameClass::Content : A80FrameClass::ClearOnly;
    // Interval draws catch the case where a post-draw clear reset the counter before present.
    if (cls == A80FrameClass::ClearOnly && drawsThisXfb > 0)
        cls = A80FrameClass::Content;

    s_st.lastClass = cls;
    if (cls == A80FrameClass::Content)
    {
        s_st.contentFrames++;
        s_st.lastGoodXfb = xfbIndex;
        s_st.lastGoodClass = cls;
        s_hadContent = true;
        s_holdLastGood = false;
        s_heldOnceInClearRun = false;
        if (s_stallSeen)
        {
            s_st.recoverySuccess++;
            s_stallSeen = false;
            if (DiagOn())
                LOG_INFO("A80: recovery success xfb={} after stall@{}", xfbIndex, s_xfbAtStall);
        }
    }
    else
    {
        s_st.clearOnlyFrames++;
        // Clear-only after content: candidate incomplete. Hold last-good for the *first*
        // clear-only in a run so a stall cannot freeze a just-cleared black frame; later
        // clear-only XFBs present normally so intentional multi-frame blanks/fades work.
        s_holdLastGood = false;
        if (s_hadContent)
        {
            s_st.invalidFrames++;
            if (!s_heldOnceInClearRun)
            {
                s_holdLastGood = true;
                s_heldOnceInClearRun = true;
            }
            if (DiagOn())
                LOG_INFO("A80: clear_only after content xfb={} drawsSinceClear={} drawsInterval={} "
                         "clears={} hold_last_good={} lastGood={}",
                         xfbIndex, sinceClear, drawsThisXfb, clears, s_holdLastGood ? 1 : 0,
                         s_st.lastGoodXfb);
        }
        else if (DiagOn())
        {
            LOG_INFO("A80: clear_only xfb={} drawsSinceClear={} drawsInterval={} clears={}", xfbIndex,
                     sinceClear, drawsThisXfb, clears);
        }
    }

    if (DiagOn() && cls == A80FrameClass::Content && (xfbIndex % 60ull) == 0ull)
    {
        LOG_INFO("A80: content xfb={} drawsSinceClear={} drawsInterval={}", xfbIndex, sinceClear,
                 drawsThisXfb);
    }
}

void A80_OnWatchdogStall(uint64_t lastPresentedXfb)
{
    std::lock_guard lk(s_mu);
    s_st.watchdogTriggers++;
    s_st.staleFrames++;
    s_st.stalled = true;
    if (!s_stallSeen)
    {
        s_stallSeen = true;
        s_xfbAtStall = lastPresentedXfb;
        s_st.recoveryAttempts++;
        LOG_WARN("A80: watchdog stall at xfb={} lastClass={} lastGood={} invalid={} clearOnly={} "
                 "holdLastGood={}",
                 lastPresentedXfb, A80_FrameClassName(s_st.lastClass), s_st.lastGoodXfb, s_st.invalidFrames,
                 s_st.clearOnlyFrames, s_holdLastGood ? 1 : 0);
    }
}

void A80_OnWatchdogProgress(uint64_t presentedXfb)
{
    std::lock_guard lk(s_mu);
    if (s_st.stalled)
    {
        s_st.stalled = false;
        if (DiagOn())
            LOG_INFO("A80: watchdog progress xfb={} (stall cleared)", presentedXfb);
    }
}

A80FrameHealthStats A80_Stats()
{
    std::lock_guard lk(s_mu);
    A80FrameHealthStats out = s_st;
    out.holdLastGood = s_holdLastGood;
    return out;
}

bool A80_ShouldHoldLastGood()
{
    std::lock_guard lk(s_mu);
    return s_holdLastGood && s_st.lastGoodXfb != 0;
}

void A80_ClearHoldLastGood()
{
    std::lock_guard lk(s_mu);
    s_holdLastGood = false;
}
