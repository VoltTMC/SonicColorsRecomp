#include "a100_frame_progress.h"

#include "../log.h"

#include <atomic>
#include <cstdlib>
#include <mutex>

namespace {

std::mutex s_mu;
A100FrameProgressSnapshot s_st{};
std::atomic<uint64_t> s_seq{0};
bool s_trace = false;
bool s_traceInit = false;
uint64_t s_lastLoggedStageSeq = 0;
uint32_t s_lastLoggedStage = 0;

bool TraceOn()
{
    if (!s_traceInit)
    {
        const char* e = std::getenv("SCR_A100_FRAME_TRACE");
        s_trace = e && e[0] && e[0] != '0';
        s_traceInit = true;
        if (s_trace) LOG_INFO("A100: FRAME_TRACE=1 — transition-only frame-progress log");
    }
    return s_trace;
}

const char* StageName(A100Stage s)
{
    switch (s)
    {
    case A100Stage::GxDisplayCopy: return "gx_copy";
    case A100Stage::XfbMemoryScheduled: return "xfb_sched";
    case A100Stage::DisplayCopyComplete: return "copy_done";
    case A100Stage::XfbStateUpdate: return "xfb_state";
    case A100Stage::ViObservesXfb: return "vi_xfb";
    case A100Stage::ViRetrace: return "vi_retrace";
    case A100Stage::HostPresent: return "present";
    case A100Stage::RetraceNotify: return "retrace_notify";
    case A100Stage::IrqUpdate: return "irq";
    case A100Stage::GuestWaitWake: return "wait_wake";
    case A100Stage::NextXfbProduced: return "next_xfb";
    default: return "?";
    }
}

} // namespace

bool A100_TraceEnabled() { return TraceOn(); }

void A100_OnStage(A100Stage stage, uint64_t xfbOrField, uint32_t extra)
{
    const uint64_t seq = s_seq.fetch_add(1, std::memory_order_relaxed) + 1;
    std::lock_guard lk(s_mu);
    s_st.seq = seq;
    s_st.lastStage = (uint32_t)stage;
    if (stage == A100Stage::HostPresent || stage == A100Stage::NextXfbProduced ||
        stage == A100Stage::GxDisplayCopy)
        s_st.lastXfb = xfbOrField;
    if (stage == A100Stage::ViRetrace)
        s_st.lastViField = xfbOrField;

    if (TraceOn())
    {
        // Transition-only: log when stage changes or every 64th event of same stage.
        const bool changed = s_lastLoggedStage != (uint32_t)stage;
        const bool periodic = (seq - s_lastLoggedStageSeq) >= 64;
        if (changed || periodic)
        {
            s_lastLoggedStage = (uint32_t)stage;
            s_lastLoggedStageSeq = seq;
            LOG_INFO("A100-trace: seq={} stage={} id={} extra={:x}", seq, StageName(stage),
                     xfbOrField, extra);
        }
    }
}

void A100_OnViWaitEnter(bool hostBacked, bool uncappedSkip)
{
    std::lock_guard lk(s_mu);
    s_st.viWaitEnters++;
    s_st.lastViWaitEnter = s_seq.load(std::memory_order_relaxed);
    if (hostBacked) s_st.viWaitHostBacked++;
    if (uncappedSkip) s_st.viWaitUncappedSkip++;
    if (TraceOn() && (s_st.viWaitEnters < 8 || (s_st.viWaitEnters % 120) == 0))
        LOG_INFO("A100-trace: vi_wait_enter n={} host={} skip={}", s_st.viWaitEnters,
                 hostBacked ? 1 : 0, uncappedSkip ? 1 : 0);
}

void A100_OnViWaitExit()
{
    uint64_t field = 0;
    {
        std::lock_guard lk(s_mu);
        s_st.viWaitExits++;
        s_st.lastViWaitExit = s_seq.load(std::memory_order_relaxed);
        field = s_st.lastViField;
    }
    A100_OnStage(A100Stage::GuestWaitWake, field, 0);
}

void A100_OnToXfb(uint64_t xfbIndex, uint32_t addr)
{
    {
        std::lock_guard lk(s_mu);
        s_st.toXfbCount++;
        s_st.lastXfb = xfbIndex;
    }
    A100_OnStage(A100Stage::GxDisplayCopy, xfbIndex, addr);
    A100_OnStage(A100Stage::NextXfbProduced, xfbIndex, addr);
}

void A100_OnPresent(uint64_t xfbIndex)
{
    {
        std::lock_guard lk(s_mu);
        s_st.presentCount++;
        s_st.lastPresent = xfbIndex;
    }
    A100_OnStage(A100Stage::HostPresent, xfbIndex, 0);
}

void A100_OnViRetrace(uint32_t fieldCount, bool diPending)
{
    {
        std::lock_guard lk(s_mu);
        s_st.retraceEvents++;
        s_st.lastViField = fieldCount;
    }
    A100_OnStage(A100Stage::ViRetrace, fieldCount, diPending ? 1 : 0);
    if (diPending)
        A100_OnStage(A100Stage::RetraceNotify, fieldCount, 1);
}

void A100_DumpStall(uint64_t lastPresentedXfb)
{
    std::lock_guard lk(s_mu);
    // Case A: VI/retrace advancing, waits completing, but no new toXFB/present.
    // Case C: wait enters without matching exits, or retrace without wait wake.
    s_st.caseHints = 0;
    const bool prodStop = (s_st.toXfbCount == 0) ||
                          (s_st.lastXfb != 0 && s_st.lastXfb == lastPresentedXfb &&
                           s_st.retraceEvents > 0);
    if (prodStop && s_st.retraceEvents > 0) s_st.caseHints |= 1; // A
    if (s_st.toXfbCount > s_st.presentCount + 1) s_st.caseHints |= 2; // B
    if (s_st.viWaitEnters > s_st.viWaitExits) s_st.caseHints |= 4; // C
    if (s_st.lastPresent && s_st.lastXfb && s_st.lastPresent + 2 < s_st.lastXfb)
        s_st.caseHints |= 8; // D

    LOG_WARN("A100-stall: xfb={} seq={} lastStage={} toXfb={} present={} retrace={} "
             "viWaitEnter={} exit={} hostBacked={} uncappedSkip={} "
             "lastViField={} lastPresent={} hints=A{}B{}C{}D{}",
             lastPresentedXfb, s_st.seq, s_st.lastStage, s_st.toXfbCount, s_st.presentCount,
             s_st.retraceEvents, s_st.viWaitEnters, s_st.viWaitExits, s_st.viWaitHostBacked,
             s_st.viWaitUncappedSkip, s_st.lastViField, s_st.lastPresent,
             (s_st.caseHints & 1) ? 1 : 0, (s_st.caseHints & 2) ? 1 : 0,
             (s_st.caseHints & 4) ? 1 : 0, (s_st.caseHints & 8) ? 1 : 0);
}

A100FrameProgressSnapshot A100_Snapshot()
{
    std::lock_guard lk(s_mu);
    return s_st;
}
