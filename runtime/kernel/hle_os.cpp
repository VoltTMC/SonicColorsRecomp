// High-level replacements for a few SDK functions that only exist for debugging output.
#include "memory.h"
#include "scheduler.h"
#include "../log.h"
#include "../game_addrs.h"
#include "../debug/a100_frame_progress.h"
#include "../cpu/cpu.h"
#include "../cpu/ppc_context.h"
#include "../perf.h"
#include "../platform/platform.h"
#include "../gx/gx_state.h"

#include <atomic>
#include <ctime>
#include <cstdlib>
#include <string>
#include "guest_os_sched.h"

void GX_FifoPublishPending();
namespace ppc { void fn_8036A290(PPCContext& ctx, uint8_t* base); }

namespace ppc
{
void fn_8033FE10(PPCContext& ctx, uint8_t* base);
void fn_8033FE50(PPCContext& ctx, uint8_t* base);
void fn_8033B950(PPCContext& ctx, uint8_t* base);
void fn_8033BB90(PPCContext& ctx, uint8_t* base);
void fn_80342DD0(PPCContext& ctx, uint8_t* base);
void fn_80343140(PPCContext& ctx, uint8_t* base);
void fn_80343140_impl(PPCContext& ctx, uint8_t* base);
void fn_80342F40_impl(PPCContext& ctx, uint8_t* base);
void fn_80344080_impl(PPCContext& ctx, uint8_t* base);
void fn_80343D00_impl(PPCContext& ctx, uint8_t* base);
void fn_80343A60_impl(PPCContext& ctx, uint8_t* base);
}
extern "C" void ovr_OSSaveContext(PPCContext& ctx, uint8_t* base);
extern "C" void ovr_OSLoadContext(PPCContext& ctx, uint8_t* base);
extern "C" void ovr_OSEnableInterrupts(PPCContext& ctx, uint8_t* base);
extern "C" void ppc_call_indirect(PPCContext& ctx, uint8_t* base, uint32_t addr);

static bool SchedOptEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A144_GUEST_SCHED_OPT");
        s = (e && e[0] == '0') ? 0 : 1;
    }
    return s != 0;
}

static bool SelectOptEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A145_SELECT_THREAD_OPT");
        s = GuestOs_OptOnUnlessZero(e);
    }
    return s != 0;
}

// A148: native OSSetThreadPriority / priority-queue update, and inline
// mtmsr around OSWakeupThread. =0 restores the recompiled bodies.
static bool PrioOptEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A148_PRIO_OPT");
        s = GuestOs_OptOnUnlessZero(e);
    }
    return s != 0;
}

static uint32_t EeBit(uint32_t msr) { return (msr & 0x8000u) ? 1u : 0u; }

static uint32_t DisableEe(PPCContext& ctx, uint8_t* base)
{
    const uint32_t old = ctx.msr;
    ppc_mtmsr(ctx, base, old & ~0x8000u);
    return EeBit(old);
}

static void RestoreEe(PPCContext& ctx, uint8_t* base, uint32_t enabled)
{
    // Same r3 as fn_8033FE50: the EE bit of the MSR before this write.
    const uint32_t m = ctx.msr;
    const uint32_t prev = EeBit(m);
    ppc_mtmsr(ctx, base, enabled ? (m | 0x8000u) : (m & ~0x8000u));
    ctx.r[3] = prev;
}

// 0 = guest caller, 1 = A144 wakeup's SelectThread, 2 = A100 VI second select.
static thread_local int t_selectKind = 0;
struct SelectKind
{
    int prev;
    explicit SelectKind(int k) : prev(t_selectKind) { t_selectKind = k; }
    ~SelectKind() { t_selectKind = prev; }
};

static int g_selectProf = -1;
static bool SelectProf()
{
    if (g_selectProf < 0)
    {
        const char* e = std::getenv("SCR_A145_SELECT_PROF");
        g_selectProf = (e && e[0] == '1') ? 1 : 0;
    }
    return g_selectProf != 0;
}

static std::atomic<uint64_t> g_selCalls, g_selEarly, g_selDemote, g_selDequeue, g_selIdle;
static std::atomic<uint64_t> g_selSave, g_selCallback, g_selEarlyNs, g_selSwitchNs;
static std::atomic<uint64_t> g_selKind[3];

static uint64_t SelectCpuNs()
{
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

// fn_80343140. Early-out (no yield) does not call the guest body. A real switch still
// saves context, runs the switch callback, and OSLoadContext (fiber switch).
static void SelectNative(PPCContext& ctx, uint8_t* base)
{
    const bool prof = SelectProf();
    const int kind = t_selectKind;
    t_selectKind = 0;
    const uint64_t t0 = prof ? SelectCpuNs() : 0;
    if (prof)
    {
        g_selCalls.fetch_add(1, std::memory_order_relaxed);
        if ((unsigned)kind < 3) g_selKind[kind].fetch_add(1, std::memory_order_relaxed);
    }

    const uint32_t arg = ctx.r[3];
    const uint32_t sda = ctx.r[13];
    const uint32_t entryR1 = ctx.r[1];
    const uint32_t entryLr = ctx.lr;
    const uint32_t entryR30 = ctx.r[30];
    const uint32_t entryR31 = ctx.r[31];
    const uint32_t frame = entryR1 - 0x10u;
    st32n(base, frame, entryR1);
    ctx.r[1] = frame;
    st32n(base, frame + 0x14u, entryLr);
    st32n(base, frame + 0xCu, entryR31);
    st32n(base, frame + 0x8u, entryR30);

    auto finish = [&](uint32_t r3, bool early) {
        ctx.r[0] = entryLr;
        ctx.r[1] = entryR1;
        ctx.lr = entryLr;
        ctx.r[30] = entryR30;
        ctx.r[31] = entryR31;
        ctx.r[3] = r3;
        if (prof)
        {
            const uint64_t dt = SelectCpuNs() - t0;
            if (early)
            {
                g_selEarly.fetch_add(1, std::memory_order_relaxed);
                g_selEarlyNs.fetch_add(dt, std::memory_order_relaxed);
            }
        }
    };

    // A positive word suspends scheduling. <=0 runs the select.
    const uint32_t sched = ld32n(base, sda + kGuestSchedOff);
    ctx.r[0] = sched;
    PPC_CMPS(0, (int32_t)sched, 0);
    if (ctx.cr[1]) { finish(0, true); return; }
    const uint32_t curCtx = ld32(base, kGuestCurrentContext);
    const uint32_t thread = ld32(base, kGuestCurrentThread);
    PPC_CMPU(0, curCtx, thread);
    if (!ctx.cr[2]) { finish(0, true); return; }

    if (thread != 0)
    {
        const uint32_t state = ld16(base, thread + 0x2C8u);
        if (state == 2)
        {
            if (arg == 0)
            {
                const uint32_t bitmap = ld32n(base, sda + kGuestPrioMapOff);
                const uint32_t prio = ld32(base, thread + 0x2D0u);
                ctx.r[0] = prio;
                ctx.r[3] = ppc_cntlzw(bitmap);
                PPC_CMPS(0, (int32_t)ctx.r[0], (int32_t)ctx.r[3]);
                if (!ctx.cr[1]) { finish(0, true); return; }
            }
            const uint32_t prio = ld32(base, thread + 0x2D0u);
            GuestOs_DemoteRunning(base, thread, sda, kGuestRunQueueBase);
            ctx.xer_ca = ((uint32_t)(~prio) + 32u) < (uint32_t)(~prio) ? 1 : 0;
            if (prof) g_selDemote.fetch_add(1, std::memory_order_relaxed);
        }
        if ((ld16(base, thread + 0x1A2u) & 2u) == 0)
        {
            ctx.r[30] = arg;
            ctx.lr = 0x80343240u;
            ctx.r[3] = thread;
            ovr_OSSaveContext(ctx, base);
            if (prof) g_selSave.fetch_add(1, std::memory_order_relaxed);
            PPC_CMPS(0, (int32_t)ctx.r[3], 0);
            if (!ctx.cr[2]) { finish(0, true); return; }
        }
    }

    if (ld32n(base, sda + kGuestPrioMapOff) == 0)
    {
        if (prof) g_selIdle.fetch_add(1, std::memory_order_relaxed);
        const uint32_t cb = ld32n(base, sda + kGuestSwitchCbOff);
        ctx.r[31] = 0x80000000u;
        ctx.r[3] = ld32(base, kGuestCurrentThread);
        ctx.r[4] = 0;
        ctx.lr = 0x80343274u;
        ppc_call_indirect(ctx, base, cb);
        if (prof) g_selCallback.fetch_add(1, std::memory_order_relaxed);
        st32(base, kGuestCurrentThread, 0);
        ctx.r[3] = kGuestIdleContext;
        ctx.lr = 0x80343288u;
        ppc::fn_8033B950(ctx, base);
        for (;;)
        {
            ovr_OSEnableInterrupts(ctx, base);
            for (;;)
            {
                if (ld32n(base, sda + kGuestPrioMapOff) != 0) break;
                if (g_ppcIrqPending) ppc_check_irq(ctx, base);
            }
            ppc::fn_8033FE10(ctx, base);
            if (ld32n(base, sda + kGuestPrioMapOff) == 0)
            {
                if (g_ppcIrqPending) ppc_check_irq(ctx, base);
                continue;
            }
            break;
        }
        ctx.r[3] = kGuestIdleContext;
        ppc::fn_8033BB90(ctx, base);
    }

    uint8_t ca = ctx.xer_ca;
    const uint32_t next = GuestOs_DequeueBest(base, sda, kGuestRunQueueBase, &ca);
    ctx.xer_ca = ca;
    if (prof) g_selDequeue.fetch_add(1, std::memory_order_relaxed);
    const uint32_t cb = ld32n(base, sda + kGuestSwitchCbOff);
    ctx.r[31] = 0x80000000u;
    ctx.r[3] = ld32(base, kGuestCurrentThread);
    ctx.r[4] = next;
    ctx.lr = 0x8034333Cu;
    ppc_call_indirect(ctx, base, cb);
    if (prof) g_selCallback.fetch_add(1, std::memory_order_relaxed);
    st32(base, kGuestCurrentThread, next);
    ctx.r[3] = next;
    ctx.lr = 0x80343348u;
    ppc::fn_8033B950(ctx, base);
    ctx.r[3] = next;
    ctx.lr = 0x80343350u;
    // Stop before OSLoadContext: that call switches fibers, and the host thread
    // keeps running the other guest until this one is resumed.
    if (prof) g_selSwitchNs.fetch_add(SelectCpuNs() - t0, std::memory_order_relaxed);
    ovr_OSLoadContext(ctx, base);
    finish(next, false);
}

void GuestSelect_LogWindow(uint64_t guestFrames)
{
    if (!SelectProf() || guestFrames == 0) return;
    const double per = (double)guestFrames;
    auto take = [](std::atomic<uint64_t>& a) { return (double)a.exchange(0, std::memory_order_relaxed); };
    const double calls = take(g_selCalls);
    const double early = take(g_selEarly);
    const double demote = take(g_selDemote);
    const double dequeue = take(g_selDequeue);
    const double idle = take(g_selIdle);
    const double save = take(g_selSave);
    const double cb = take(g_selCallback);
    const double earlyNs = take(g_selEarlyNs);
    const double switchNs = take(g_selSwitchNs);
    const double k0 = take(g_selKind[0]);
    const double k1 = take(g_selKind[1]);
    const double k2 = take(g_selKind[2]);
    LOG_INFO("A145-select: calls/frame {:.1f} early {:.1f} ({:.3f} ms) demote {:.1f} dequeue {:.1f} "
             "idle {:.1f} save {:.1f} callback {:.1f} switch {:.3f} ms kind guest/wake/vi {:.1f}/{:.1f}/{:.1f}",
             calls / per, early / per, (earlyNs / 1e6) / per, demote / per, dequeue / per,
             idle / per, save / per, cb / per, (switchNs / 1e6) / per, k0 / per, k1 / per, k2 / per);
}

extern uint32_t g_viFieldCount;
extern "C" void ppc_check_irq(PPCContext& ctx, uint8_t* base);

// Minimal guest printf: pulls integer arguments from r[firstGpr..10] then the
// stack overflow area, floating point arguments from f1..f8.
std::string GuestFormat(PPCContext& ctx, uint32_t fmtAddr, int firstGpr)
{
    std::string out;
    int gpr = firstGpr, fpr = 1;
    uint32_t stackArg = ctx.r[1] + 8;
    auto nextInt = [&]() -> uint32_t {
        if (gpr <= 10) return ctx.r[gpr++];
        uint32_t v = Read32(stackArg);
        stackArg += 4;
        return v;
    };
    auto nextDouble = [&]() -> double {
        if (fpr <= 8) return ctx.f[fpr++].f64;
        stackArg = (stackArg + 7) & ~7u;
        uint64_t b = Read64(stackArg);
        stackArg += 8;
        double d;
        memcpy(&d, &b, 8);
        return d;
    };
    const char* f = (const char*)GuestPtr(fmtAddr);
    for (int guard = 0; *f && guard < 4096; guard++, f++)
    {
        if (*f != '%')
        {
            out += *f;
            continue;
        }
        std::string spec = "%";
        f++;
        while (*f && strchr("-+ #0123456789.*", *f))
        {
            if (*f == '*') spec += std::to_string((int32_t)nextInt());
            else spec += *f;
            f++;
        }
        bool isLong = false;
        while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 'j' || *f == 't')
        {
            if (*f == 'l') isLong = true;
            f++;
        }
        char conv = *f;
        char buf[512];
        switch (conv)
        {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': case 'c':
            spec += conv;
            snprintf(buf, sizeof(buf), spec.c_str(), nextInt());
            out += buf;
            break;
        case 'p':
            snprintf(buf, sizeof(buf), "%08x", nextInt());
            out += buf;
            break;
        case 's':
        {
            uint32_t a = nextInt();
            spec += 's';
            snprintf(buf, sizeof(buf), spec.c_str(), a ? (const char*)GuestPtr(a) : "(null)");
            out += buf;
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G':
            spec += conv;
            snprintf(buf, sizeof(buf), spec.c_str(), nextDouble());
            out += buf;
            break;
        case '%':
            out += '%';
            break;
        case 0:
            return out;
        default:
            out += spec;
            out += conv;
            break;
        }
    }
    return out;
}

static void TrimNewline(std::string& s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
}

// OSReport(const char* fmt, ...)
PPC_OVERRIDE(OSReport)
{
    std::string s = GuestFormat(ctx, ctx.r[3], 4);
    TrimNewline(s);
    if (s.empty()) return;
    // Surface Wisp / boost / phantom pickup chatter for Phase 7 verification.
    const bool wisp = s.find("pixie") != std::string::npos || s.find("Pixie") != std::string::npos
        || s.find("wisp") != std::string::npos || s.find("Wisp") != std::string::npos
        || s.find("boost") != std::string::npos || s.find("Boost") != std::string::npos
        || s.find("phantom") != std::string::npos || s.find("Phantom") != std::string::npos
        || s.find("ReleaseBox") != std::string::npos;
    if (wisp) LOG_INFO("[OSReport:wisp] {}", s);
    else LOG_INFO("[OSReport] {}", s);
}

// OSPanic(const char* file, int line, const char* fmt, ...)
PPC_OVERRIDE(OSPanic)
{
    std::string s = GuestFormat(ctx, ctx.r[5], 6);
    TrimNewline(s);
    FATAL("OSPanic {}:{}: {}", (const char*)GuestPtr(ctx.r[3]), ctx.r[4], s);
}

// OSFatal(GXColor fg, GXColor bg, const char* msg)
PPC_OVERRIDE(OSFatal)
{
    std::string s = (const char*)GuestPtr(ctx.r[5]);
    FATAL("OSFatal (called from {:08x}): {}", ctx.lr, s);
}

// Guest SDA (r13) captured from VI calls — used by VI::OnEvent to mirror host fields.
uint32_t g_viGuestSda = 0;

static constexpr uint32_t kSelectThread = 0x80343140;

static void YieldGuestThreads(PPCContext& ctx, uint8_t* base)
{
    // SelectThread(0) while RUNNING demotes current to READY, enqueues it on the
    // run queue, and switches to the highest-priority READY peer (see 80343190).
    // Do not force WAITING here — that orphans the fiber off every queue.
    PPCFunc sel = ppc_lookup(kSelectThread);
    if (!sel) return;
    const uint32_t save3 = ctx.r[3];
    ctx.r[3] = 0;
    SelectKind kind(2);
    sel(ctx, base);
    ctx.r[3] = save3;
}

static bool SdaOk(uint32_t sda)
{
    return sda >= 0x80000000u && sda < 0x81800000u;
}

// u32 VIGetRetraceCount(void). The game paces frames by spinning on this until enough
// retraces have passed; once the value stops changing, sleep until the next interrupt
// instead of burning a host core.
PPC_OVERRIDE(VIGetRetraceCount)
{
    static uint32_t last = ~0u, repeats = 0;
    if (ctx.r[13])
        g_viGuestSda = ctx.r[13];
    if (Perf_UncappedFrameWaitActive())
    {
        ctx.r[3] = 0x7FFFFFFFu;
        repeats = 0;
        last = ctx.r[3];
        Perf_OnViSpinSample(false);
        return;
    }
    // Host field is the guest-visible count (A99: SDA/ISR lagged while host VI ran).
    ctx.r[3] = g_viFieldCount;
    if (ctx.r[3] != last)
    {
        last = ctx.r[3];
        repeats = 0;
        Perf_OnViSpinSample(false);
    }
    else
    {
        Perf_OnViSpinSample(true);
        if (++repeats > 64 && (ctx.msr & MSR_EE))
        {
            Sched_IdleWait();
            ppc_check_irq(ctx, base);
        }
    }
}

// FrameLoopWait after the EQ spin: drain pending VI register writes (IRQ-paced on
// hardware). Under --frame-rate 0 this was the remaining ~60 Hz lock together with
// VIWaitNextRetrace — host XFB present does not need VI scanout latch timing.
PPC_OVERRIDE(VIFlushAndWait)
{
    if (Perf_UncappedFrameWaitActive())
    {
        Perf_OnViPostWaitSample(true);
        return;
    }
    Perf_OnViPostWaitSample(false);
    PPC_ORIGINAL(VIFlushAndWait);
}

// Keep SDK OSSleepThread path (SelectThread + ISR callbacks). Host-backed VIWait
// repeatedly wedged boot at xfb=0. Uncapped FrameLoopWait still skips.
//
// A152 (opt-in SCR_A152_RENDER_VI_BURST=1): dense Thread-A VIWaits
// (LR 8063A4E8 / 8063A218). Measured alone: still 3 host fields/XFB.
// A154 (SCR_A154_RENDER_PHASE_BURST=1): also burst Thread-B VIWait
// (LR 8063A450) with a *separate* synth budget. Thread B is the once/field
// Resume of manager+0x398 (fn_8063A520); A152 left it on real VI so C only
// got one slice per host field. Separate budgets avoid the A152 shared-
// counter desync. Default off until a5q proves unique XFB/s moves.
// FrameLoopWait (LR 800127d0) and g_viFieldCount stay real 60 Hz.
static bool RenderViBurstEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A152_RENDER_VI_BURST");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

static bool RenderPhaseBurstEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A154_RENDER_PHASE_BURST");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

// Thread A (fn_8063A4C8): gap-dominating wait. Thread B (fn_8063A420): Resume
// pacer for manager+0x398 — A154 target.
static bool IsThreadAViWaitLr(uint32_t lr)
{
    return lr == 0x8063A4E8u || lr == 0x8063A218u;
}

static bool IsThreadBViWaitLr(uint32_t lr)
{
    return lr == 0x8063A450u;
}

// Synthetic retrace side-effects for a skipped render VIWait: bump the guest
// SDA field count (what render phases read), run pre/post callbacks, and wake
// other VI-queue waiters. Host g_viFieldCount / VI timer stay untouched so
// FrameLoopWait and guest_vi_hz remain real 60 Hz.
static void SyntheticRetraceForRenderSkip(PPCContext& ctx, uint8_t* base, uint32_t sda)
{
    if (!SdaOk(sda)) return;
    const uint32_t countEa = sda - 22868u; // SDA−0xA6AC
    const uint32_t count = ld32n(base, countEa) + 1u;
    st32n(base, countEa, count);
    const uint32_t pre = ld32n(base, sda - 22912u);  // SDA−0xA680
    const uint32_t post = ld32n(base, sda - 22916u); // SDA−0xA67C
    const uint32_t save3 = ctx.r[3];
    const uint32_t saveLr = ctx.lr;
    if (pre)
    {
        ctx.r[3] = count;
        ctx.lr = 0x8035239Cu;
        ppc_call_indirect(ctx, base, pre);
    }
    if (post)
    {
        ctx.r[3] = count;
        ctx.lr = 0x80352784u;
        ppc_call_indirect(ctx, base, post);
    }
    const uint32_t queue = sda - 22904u; // VI wait queue (A100)
    if (SchedOptEnabled())
    {
        const uint32_t enabled = PrioOptEnabled() ? DisableEe(ctx, base)
                                                  : (ppc::fn_8033FE10(ctx, base), ctx.r[3]);
        GuestOs_WakeupQueue(base, queue, sda, kGuestRunQueueBase);
        if (PrioOptEnabled())
            RestoreEe(ctx, base, enabled);
        else
        {
            ctx.r[3] = enabled;
            ppc::fn_8033FE50(ctx, base);
        }
    }
    else
    {
        ctx.r[3] = queue;
        PPC_ORIGINAL(OSWakeupThread);
    }
    ctx.r[3] = save3;
    ctx.lr = saveLr;
}

PPC_OVERRIDE(VIWaitNextRetrace)
{
    if (ctx.r[13])
        g_viGuestSda = ctx.r[13];
    if (Perf_UncappedFrameWaitActive())
    {
        A100_OnViWaitEnter(/*hostBacked=*/false, /*uncappedSkip=*/true);
        A100_OnViWaitExit();
        Perf_OnViPostWaitSample(true);
        return;
    }
    A100_OnViWaitEnter(/*hostBacked=*/false, /*uncappedSkip=*/false);
    Perf_OnViPostWaitSample(false);
    const uint32_t lr = ctx.lr;
    const bool dense = Perf_LastXfbDraws() >= 800;
    const bool burstA = RenderViBurstEnabled() && IsThreadAViWaitLr(lr) && dense;
    // A154 also enables Thread-A synth so +0x50 / fn_80636D50 stay in step
    // with Thread-B's +0x4C / Resume of +0x398.
    const bool burstB = RenderPhaseBurstEnabled() && dense &&
                        (IsThreadBViWaitLr(lr) || IsThreadAViWaitLr(lr));
    if (burstA || burstB)
    {
        // Separate budgets: sharing one counter between A and B desynced sleeps
        // (A152). Up to two synthetics per unique XFB, then one real sleep.
        static uint64_t s_armXfbA = ~0ull, s_armXfbB = ~0ull;
        static uint32_t s_synthLeftA = 0, s_synthLeftB = 0;
        const uint64_t xfb = Perf_XfbFrameIndex();
        uint64_t* armXfb = IsThreadBViWaitLr(lr) ? &s_armXfbB : &s_armXfbA;
        uint32_t* synthLeft = IsThreadBViWaitLr(lr) ? &s_synthLeftB : &s_synthLeftA;
        if (xfb != *armXfb)
        {
            *armXfb = xfb;
            *synthLeft = 2;
        }
        if (*synthLeft > 0)
        {
            --*synthLeft;
            SyntheticRetraceForRenderSkip(ctx, base, ctx.r[13] ? ctx.r[13] : g_viGuestSda);
            YieldGuestThreads(ctx, base);
            Perf_OnViWaitEnter(lr);
            Perf_OnViWaitExit();
            A100_OnViWaitExit();
            return;
        }
        Perf_OnViWaitEnter(lr);
        PPC_ORIGINAL(VIWaitNextRetrace);
        Perf_OnViWaitExit();
        *synthLeft = 2;
        A100_OnViWaitExit();
        return;
    }
    Perf_OnViWaitEnter(lr);
    PPC_ORIGINAL(VIWaitNextRetrace);
    Perf_OnViWaitExit();
    A100_OnViWaitExit();
}

// A155: last cond-wait queue from OSWaitCond (LR 803414E0). After a drained
// Thread-C slice, wake this queue so main can submit the next phase inside the
// same host field. 0 = unknown.
static uint32_t s_a155CondSleepQueue = 0;

// A159: GXDrawDone PE wait (LR 80369FAC). Heavy MainFrameUpdate is ~25–35 ms of
// which PictureFrameDriver is ~0.1 ms — this sleep waits for PE finish after the
// GX thread drains ~2000+ draws (~topDecode). Opt-in SCR_A159_DRAWDONE_SYNC=1:
// publish + SyncGPU then run the PE ISR and skip the OSSleep, so any interrupt
// delivery pad past decode is removed. Default off until a5q proves a win.
static bool DrawDoneSyncEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A159_DRAWDONE_SYNC");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

PPC_OVERRIDE(OSSleepThread)
{
    Perf_OnOsSleepEnter(ctx.lr);
    if (ctx.lr == 0x803414E0u)
    {
        const uint32_t q = ctx.r[3];
        if (q >= 0x80000000u && q < 0x81800000u)
            s_a155CondSleepQueue = q;
    }
    if (DrawDoneSyncEnabled() && ctx.lr == 0x80369FACu)
    {
        GX_FifoPublishPending();
        (void)GX_SyncGPU();
        // PE finish BP has been executed; run the guest ISR body (sets SDA−0xA8F8
        // and would wake this queue) then return without sleeping.
        const uint32_t save3 = ctx.r[3];
        const uint32_t save4 = ctx.r[4];
        const uint32_t saveLr = ctx.lr;
        ctx.r[4] = 0;
        ctx.lr = 0x80369FACu;
        ppc::fn_8036A290(ctx, base);
        ctx.r[3] = save3;
        ctx.r[4] = save4;
        ctx.lr = saveLr;
        Perf_OnOsSleepExit();
        return;
    }
    PPC_ORIGINAL(OSSleepThread);
    Perf_OnOsSleepExit();
}

// A153: GX worker (fn_80607EB0) Suspends itself after each slice (LR 80608038).
// Resume is VI-tied → heavy needs ~3 fields/XFB. Skipping Suspend alone busy-
// loops the worker and starves idle/VI (~5 unique XFB/s, hist 4+). Instead:
// skip the blocking Suspend, YieldGuestThreads once so peers (incl. VI/main)
// run, then continue the worker loop. Progress gate: after 3 host fields with
// no new XFB, one real Suspend. SCR_A153_GX_SUSPEND_SKIP=0 disables.
// Default off until a matched a5q run proves unique XFB/s moves.
static bool GxSuspendSkipEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A153_GX_SUSPEND_SKIP");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

static bool IsGxWorkerSelfSuspendLr(uint32_t lr)
{
    // 80608038: fn_80607EB0 slice end (skipping this starves the scheduler).
    // 8063A5C8: fn_8063A520 (thread at manager+0x398) slice end — Resume is
    // once/field from the VIWait loop at 8063A480. That is the A153 target.
    return lr == 0x8063A5C8u;
}

PPC_OVERRIDE(OSSuspendThread)
{
    if (GxSuspendSkipEnabled() && IsGxWorkerSelfSuspendLr(ctx.lr) &&
        Perf_LastXfbDraws() >= 800)
    {
        static uint64_t s_armXfb = ~0ull;
        static uint32_t s_hostViAtArm = 0;
        const uint64_t xfb = Perf_XfbFrameIndex();
        const uint32_t vi = g_viFieldCount;
        if (xfb != s_armXfb)
        {
            s_armXfb = xfb;
            s_hostViAtArm = vi;
        }
        if ((uint32_t)(vi - s_hostViAtArm) >= 3u)
        {
            PPC_ORIGINAL(OSSuspendThread);
            s_hostViAtArm = g_viFieldCount;
            return;
        }
        YieldGuestThreads(ctx, base);
        ctx.r[3] = 0;
        return;
    }
    PPC_ORIGINAL(OSSuspendThread);
}

// A153 resume-burst: after a dense GX Resume, Yield and re-Resume while the
// worker's suspend count is still >0 (it self-suspended again). Up to two
// extra kicks per host Resume so three slices can finish in one field.
// SCR_A153_GX_RESUME_BURST=1 enables. Default off.
static bool GxResumeBurstEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A153_GX_RESUME_BURST");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

static bool IsGxWorkerResumeKickLr(uint32_t lr)
{
    // Measured A153-resume heavy: these are the non-1/field kicks. Render
    // VI loop Resume at 8063a480 is once/field on a different thread.
    return lr == 0x801269C0u || lr == 0x803441ECu;
}

static bool IsRenderWorkerResumeLr(uint32_t lr) { return lr == 0x8063A480u; }

// A154: SelectThread(0) only preempts when the RUNNING thread's priority number
// is *strictly worse* than the best READY (equal prio keeps the caller). Thread B
// (fn_8063A420) synth-VIWaits + Resume of manager+0x398 without sleeping, so a
// plain Yield never runs Thread C — measured 1665 Resumes vs ~185 C switches.
// Demote the caller below C, Yield until C self-Suspends, restore.
// A155: after C Suspends, wake the last OSWaitCond sleep queue (803414E0) and
// Yield so main can submit the next phase before Thread B's next synth VIWait.
static void DrainRenderWorkerSlice(PPCContext& ctx, uint8_t* base, uint32_t worker)
{
    if (!ctx.r[13] || worker < 0x80000000u || worker >= 0x81800000u) return;
    const uint32_t save3 = ctx.r[3];
    ppc::fn_80342DD0(ctx, base);
    const uint32_t self = ctx.r[3];
    ctx.r[3] = save3;
    if (self < 0x80000000u || self >= 0x81800000u || self == worker) return;

    const uint32_t selfPrio = ld32n(base, self + 0x2D0u);
    const uint32_t selfBase = ld32n(base, self + 0x2D4u);
    const uint32_t wPrio = ld32n(base, worker + 0x2D0u);
    const bool demote = (int32_t)selfPrio <= (int32_t)wPrio && (int32_t)wPrio < 31;
    if (demote)
    {
        bool needSelect = false;
        GuestOs_SetThreadPriority(base, ctx.r[13], self, wPrio + 1u, &needSelect);
    }
    for (int y = 0; y < 64; y++)
    {
        if ((int32_t)ld32n(base, worker + 0x2CCu) > 0) break;
        YieldGuestThreads(ctx, base);
    }
    // Wake main's cond wait so phase 2/3 work can be queued inside this field.
    const uint32_t q = s_a155CondSleepQueue;
    if (q >= 0x80000000u && q < 0x81800000u &&
        (int32_t)ld32n(base, worker + 0x2CCu) > 0)
    {
        const uint32_t save3b = ctx.r[3];
        const uint32_t saveLr = ctx.lr;
        ctx.r[3] = q;
        ctx.lr = 0x8063A480u;
        PPC_ORIGINAL(OSWakeupThread);
        ctx.r[3] = save3b;
        ctx.lr = saveLr;
        for (int y = 0; y < 16; y++)
            YieldGuestThreads(ctx, base);
    }
    if (demote)
    {
        bool needSelect = false;
        GuestOs_SetThreadPriority(base, ctx.r[13], self, selfBase, &needSelect);
    }
}

PPC_OVERRIDE(OSResumeThread)
{
    const uint32_t lr = ctx.lr;
    Perf_OnOsResumeEnter(lr);
    const uint32_t thread = ctx.r[3];
    const bool denseOk = Perf_LastXfbDraws() >= 800 &&
                         thread >= 0x80000000u && thread < 0x81800000u;
    const bool a154 = RenderPhaseBurstEnabled() && denseOk;
    // A153 opt-in: GX kick LRs only. A154: same burst + demote-drain, and also
    // drain Thread C after 8063A480 (phase VIWait synth alone left GX at ~1040).
    const bool gxKick = IsGxWorkerResumeKickLr(lr);
    const bool burst = (GxResumeBurstEnabled() || a154) && gxKick && denseOk;
    const bool drainC = a154 && IsRenderWorkerResumeLr(lr);
    PPC_ORIGINAL(OSResumeThread);
    if (drainC || (a154 && gxKick))
        DrainRenderWorkerSlice(ctx, base, thread);
    if (!burst) return;
    // Let the worker run until it self-Suspends, then kick again (up to 2
    // extras) so three slices can finish inside one host field.
    for (int i = 0; i < 2; i++)
    {
        if ((int32_t)ld32n(base, thread + 0x2CCu) <= 0)
        {
            // Still running / empty — demote-drain once more then stop.
            if (a154) DrainRenderWorkerSlice(ctx, base, thread);
            if ((int32_t)ld32n(base, thread + 0x2CCu) <= 0) break;
        }
        const uint32_t save3 = ctx.r[3];
        const uint32_t saveLr = ctx.lr;
        ctx.r[3] = thread;
        ctx.lr = lr;
        PPC_ORIGINAL(OSResumeThread);
        ctx.r[3] = save3;
        ctx.lr = saveLr;
        if (a154) DrainRenderWorkerSlice(ctx, base, thread);
    }
}

// A155: Event Set/Wait — caller LR hist under SCR_A151_TRACE (picture-complete).
// A156 (rejected): EventWait burst on 8052F568/80524404. Tripled worker Sets
// (80524c9c/80524f8c) but begin Set 80524360 and unique XFB stayed ~20; shared
// synth budget also left 80524404 at 1/XFB. Opt-in SCR_A156_EVENT_WAIT_BURST=1
// remains for diagnostics. Default off.
static bool EventWaitBurstEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A156_EVENT_WAIT_BURST");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

static bool IsPictureEventWaitLr(uint32_t lr)
{
    return lr == 0x8052F568u || lr == 0x80524404u;
}

PPC_OVERRIDE(EventSet)
{
    Perf_OnEventSetEnter(ctx.lr);
    PPC_ORIGINAL(EventSet);
}

PPC_OVERRIDE(EventWait)
{
    Perf_OnEventWaitEnter(ctx.lr);
    const uint32_t lr = ctx.lr;
    const uint32_t ev = ctx.r[3];
    if (EventWaitBurstEnabled() && IsPictureEventWaitLr(lr) &&
        Perf_LastXfbDraws() >= 800 &&
        ev >= 0x80000000u && ev < 0x81800000u)
    {
        static uint64_t s_armXfb = ~0ull;
        static uint32_t s_left = 0;
        const uint64_t xfb = Perf_XfbFrameIndex();
        if (xfb != s_armXfb)
        {
            s_armXfb = xfb;
            s_left = 2;
        }
        if (s_left > 0 && ld8(base, ev) == 0)
        {
            --s_left;
            st8(base, ev, 1);
            ctx.r[3] = 1;
            return;
        }
        PPC_ORIGINAL(EventWait);
        s_left = 2;
        return;
    }
    PPC_ORIGINAL(EventWait);
}

// A157 (rejected): fn_80524B4C dt→tick at obj+0x4F4. Hypothesis: heavy
// computes tick=3 and spans three VI fields. Evidence (SCR_A151_TRACE): stock
// mode=0 already yields tick 1→1 on ~2400-draw windows; forcing +0x550=1
// changes nothing; unique XFB/s stays ~20 / hist 3. Opt-in
// SCR_A157_PICTURE_TICK_CLAMP=1 only. Default off.
static bool PictureTickClampEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A157_PICTURE_TICK_CLAMP");
        s = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s != 0;
}

PPC_OVERRIDE(PictureFrameUpdate)
{
    const uint32_t obj = ctx.r[3];
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    const uint32_t tickBefore =
        (trace && obj >= 0x80000000u && obj < 0x81800000u - 0x4F8u)
            ? ld32(base, obj + 0x4F4u)
            : 0;
    if (PictureTickClampEnabled() &&
        obj >= 0x80000000u && obj < 0x81800000u - 0x554u)
    {
        const uint32_t mode = ld32(base, obj + 0x550u);
        st32(base, obj + 0x550u, 1u);
        PPC_ORIGINAL(PictureFrameUpdate);
        st32(base, obj + 0x550u, mode);
    }
    else
    {
        PPC_ORIGINAL(PictureFrameUpdate);
    }
    if (trace)
    {
        static uint32_t s_n = 0;
        if ((++s_n % 32u) == 1u)
        {
            const uint32_t tickAfter =
                (obj >= 0x80000000u && obj < 0x81800000u - 0x4F8u)
                    ? ld32(base, obj + 0x4F4u)
                    : 0;
            const uint32_t mode =
                (obj >= 0x80000000u && obj < 0x81800000u - 0x554u)
                    ? ld32(base, obj + 0x550u)
                    : 0;
            const double ms =
                (Platform_PerfCounter() - t0) * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A157: PictureFrameUpdate mode={} tick {}→{} {:.2f}ms draws={}",
                     mode, tickBefore, tickAfter, ms, Perf_LastXfbDraws());
        }
    }
}

// A158: fn_80524278 begins a picture and EventSets obj+0x3B8 — the same event
// the 8052F548 worker Waits on (init passes +0x3B8 into worker+0x8). Timing
// under SCR_A151_TRACE: LR + wall + entry flags; if begin spans fields that is
// the gate after A157. Default: measure only (no behavior change).
PPC_OVERRIDE(PictureFrameBegin)
{
    const uint32_t obj = ctx.r[3];
    const uint32_t lr = ctx.lr;
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint32_t vt =
        (trace && obj >= 0x80000000u && obj < 0x81800000u - 4u)
            ? ld32(base, obj)
            : 0;
    const uint8_t begun =
        (trace && obj >= 0x80000000u && obj < 0x81800000u - 0x4E9u)
            ? ld8(base, obj + 0x4E8u)
            : 0;
    const uint32_t flags =
        (trace && obj >= 0x80000000u && obj < 0x81800000u - 0x554u)
            ? ld32(base, obj + 0x568u)
            : 0;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    static uint64_t s_prev = 0;
    const uint64_t gapTicks = (trace && s_prev) ? (t0 - s_prev) : 0;
    PPC_ORIGINAL(PictureFrameBegin);
    if (trace)
    {
        const uint64_t t1 = Platform_PerfCounter();
        s_prev = t1;
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (t1 - t0) * 1000.0 / Platform_PerfFrequency();
            const double gapMs =
                gapTicks * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A158: PictureFrameBegin lr={:08x} vt={:08x} obj={:08x} "
                     "begun={} flags={:x} {:.2f}ms gap={:.1f}ms draws={}",
                     lr, vt, obj, begun, flags, ms, gapMs, Perf_LastXfbDraws());
        }
    }
}

PPC_OVERRIDE(PictureFrameDriver)
{
    const uint32_t lr = ctx.lr;
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    static uint64_t s_prev = 0;
    const uint64_t gapTicks = (trace && s_prev) ? (t0 - s_prev) : 0;
    PPC_ORIGINAL(PictureFrameDriver);
    if (trace)
    {
        const uint64_t t1 = Platform_PerfCounter();
        s_prev = t1;
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (t1 - t0) * 1000.0 / Platform_PerfFrequency();
            const double gapMs =
                gapTicks * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A158: PictureFrameDriver lr={:08x} {:.2f}ms gap={:.1f}ms draws={}",
                     lr, ms, gapMs, Perf_LastXfbDraws());
        }
    }
}

PPC_OVERRIDE(PictureFrameWait)
{
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    PPC_ORIGINAL(PictureFrameWait);
    if (trace)
    {
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (Platform_PerfCounter() - t0) * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A158: PictureFrameWait {:.2f}ms draws={}", ms, Perf_LastXfbDraws());
        }
    }
}

PPC_OVERRIDE(MainFrameUpdate)
{
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    static uint64_t s_prev = 0;
    const uint64_t gapTicks = (trace && s_prev) ? (t0 - s_prev) : 0;
    PPC_ORIGINAL(MainFrameUpdate);
    if (trace)
    {
        const uint64_t t1 = Platform_PerfCounter();
        s_prev = t1;
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (t1 - t0) * 1000.0 / Platform_PerfFrequency();
            const double gapMs =
                gapTicks * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A158: MainFrameUpdate {:.2f}ms gap={:.1f}ms draws={}",
                     ms, gapMs, Perf_LastXfbDraws());
        }
    }
}

PPC_OVERRIDE(MainGxSync)
{
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    PPC_ORIGINAL(MainGxSync);
    if (trace)
    {
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (Platform_PerfCounter() - t0) * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A158: MainGxSync {:.2f}ms draws={}", ms, Perf_LastXfbDraws());
        }
    }
}

// A159: fn_8053F07C is the post-picture render walk from fn_80014BD0. Heavy
// MainFrameUpdate is ~33–35 ms while PictureFrameDriver is ~0.1 ms — this walk
// (or GXDrawDone in MainGxSync) is the remaining wall time.
PPC_OVERRIDE(MainRenderWalk)
{
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    PPC_ORIGINAL(MainRenderWalk);
    if (trace)
    {
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (Platform_PerfCounter() - t0) * 1000.0 / Platform_PerfFrequency();
            LOG_INFO("A159: MainRenderWalk {:.2f}ms draws={}", ms, Perf_LastXfbDraws());
        }
    }
}

PPC_OVERRIDE(GXDrawDone)
{
    const bool trace = std::getenv("SCR_A151_TRACE") != nullptr &&
                       Perf_LastXfbDraws() >= 800;
    const uint64_t t0 = trace ? Platform_PerfCounter() : 0;
    GXFifoLiveness live{};
    if (trace) live = GX_FifoLiveness();
    PPC_ORIGINAL(GXDrawDone);
    if (trace)
    {
        static uint32_t s_n = 0;
        if ((++s_n % 16u) == 1u)
        {
            const double ms =
                (Platform_PerfCounter() - t0) * 1000.0 / Platform_PerfFrequency();
            const size_t back =
                live.localW > live.ringR ? (live.localW - live.ringR) : 0;
            LOG_INFO("A159: GXDrawDone {:.2f}ms draws={} backlog={} gather={} "
                     "gpuSleep={} peFin={} cpuWait={}",
                     ms, Perf_LastXfbDraws(), (unsigned)back, live.gatherCount,
                     live.gpuSleeping, live.peFinishInt, live.cpuWaiting);
        }
    }
}

// A145: same decision, queues and OSSave/OSLoad as fn_80343140.
// SCR_A145_SELECT_THREAD_OPT=0 uses that body.
// A148: fn_80344080. Interrupts bracket the queue update. SelectThread runs
// only when the reschedule flag is set, still inside the disabled window.
PPC_OVERRIDE(OSSetThreadPriority)
{
    const uint32_t thread = ctx.r[3];
    const uint32_t priority = ctx.r[4];
    if (!PrioOptEnabled())
    {
        ppc::fn_80344080_impl(ctx, base);
        return;
    }
    if ((int32_t)priority < 0 || (int32_t)priority > 31)
    {
        ctx.r[3] = 0;
        return;
    }
    const uint32_t enabled = DisableEe(ctx, base);
    bool needSelect = false;
    GuestOs_SetThreadPriority(base, ctx.r[13], thread, priority, &needSelect);
    if (needSelect)
    {
        ctx.r[3] = 0;
        SelectKind kind(0);
        ppc::fn_80343140(ctx, base);
    }
    RestoreEe(ctx, base, enabled);
    ctx.r[3] = 1;
}

// A148: fn_80342F40. Direct callers (not only OSSetThreadPriority) hit this.
PPC_OVERRIDE(OSChangeThreadPriority)
{
    if (!PrioOptEnabled())
    {
        ppc::fn_80342F40_impl(ctx, base);
        return;
    }
    ctx.r[3] = GuestOs_ChangeThreadPriority(base, ctx.r[13], ctx.r[3], ctx.r[4]);
}

PPC_OVERRIDE(SelectThread)
{
    if (!SelectOptEnabled())
    {
        ppc::fn_80343140_impl(ctx, base);
    }
    else
        SelectNative(ctx, base);
}

// A100 Case C: after waking the VI wait queue, force SelectThread so a READY
// waiter (often the prio-14 render loop at fn_8063A4C8) actually gets the CPU.
// A99 stalls left that thread READY on SDA−22904 while a higher-prio thread ran.
static std::atomic<uint64_t> s_wakeN, s_wakeIdle, s_wakeEmpty, s_wakeSelect;
static int WakeTrace()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A151_TRACE");
        s = (e && e[0] == '1') ? 1 : 0;
    }
    return s;
}
void GuestWake_Take(uint64_t& n, uint64_t& idle, uint64_t& empty, uint64_t& sel)
{
    n = s_wakeN.exchange(0);
    idle = s_wakeIdle.exchange(0);
    empty = s_wakeEmpty.exchange(0);
    sel = s_wakeSelect.exchange(0);
}

PPC_OVERRIDE(OSWakeupThread)
{
    const uint32_t queue = ctx.r[3];
    // The idle thread (803EBF3C) calls this in a loop. An empty queue with no
    // pending reschedule has nothing to unlink and nothing to switch to.
    // The loop checks interrupts itself on the next instruction.
    if (SchedOptEnabled() && SdaOk(ctx.r[13]) && queue &&
        ld32n(base, queue) == 0 && ld32n(base, ctx.r[13] + kGuestReschedOff) == 0 &&
        !(g_viGuestSda && queue == g_viGuestSda - 22904u))
    {
        // Idle thread: sleep until the timer or a device completion. Spinning
        // here was the whole heavy-scene gap (tens of millions of empty wakes).
        if (ctx.lr >= 0x803EBF3Cu && ctx.lr < 0x803EBF54u)
            Sched_IdleWait();
        return;
    }
    if (WakeTrace())
    {
        s_wakeN.fetch_add(1, std::memory_order_relaxed);
        if (ctx.lr >= 0x803EBF3Cu && ctx.lr < 0x803EBF54u)
            s_wakeIdle.fetch_add(1, std::memory_order_relaxed);
        else
            Perf_OnOsWakeEnter(ctx.lr);
        if (!queue || !ld32n(base, queue))
            s_wakeEmpty.fetch_add(1, std::memory_order_relaxed);
    }
    // A144: same links and SelectThread(0) as fn_80343F80, without the
    // recompiled walk. SCR_A144_GUEST_SCHED_OPT=0 uses that body.
    if (SchedOptEnabled() && SdaOk(ctx.r[13]) && queue)
    {
        const uint32_t enabled = PrioOptEnabled() ? DisableEe(ctx, base)
                                                  : (ppc::fn_8033FE10(ctx, base), ctx.r[3]);
        GuestOs_WakeupQueue(base, queue, ctx.r[13], kGuestRunQueueBase);
        if (ld32n(base, ctx.r[13] + kGuestReschedOff) != 0)
        {
            ctx.r[3] = 0;
            SelectKind kind(1);
            if (WakeTrace()) s_wakeSelect.fetch_add(1, std::memory_order_relaxed);
            ppc::fn_80343140(ctx, base);
        }
        if (PrioOptEnabled())
            RestoreEe(ctx, base, enabled);
        else
        {
            ctx.r[3] = enabled;
            ppc::fn_8033FE50(ctx, base);
        }
    }
    else
        PPC_ORIGINAL(OSWakeupThread);
    if (SdaOk(g_viGuestSda) && queue == g_viGuestSda - 22904u)
        YieldGuestThreads(ctx, base);
}
