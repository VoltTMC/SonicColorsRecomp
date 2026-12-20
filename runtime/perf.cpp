#include "kernel/scheduler.h"
#include "perf.h"
#include <algorithm>
#include <mutex>
#include <vector>
#include "log.h"
#include <ctime>
#if !defined(_WIN32)
#include <csignal>
#include <ucontext.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <sys/time.h>
#endif
#include <fstream>
#include "platform/platform.h"
#include "game_addrs.h"
#include "kernel/memory.h"
#include "kernel/scheduler.h"
#include "kernel/threads.h"
#include "kernel/guest_os_sched.h"
#include "cpu/cpu.h"
#include "cpu/ppc_context.h"
#include "gx/video.h"
#include "gx/gx_state.h"
#include "gx/host_vtx_cache.h"
#include "gx/vertex_loader.h"
#include "gx/gfx_native.h"
#include "audio/music_mod.h"
#include "debug/a1_xf_capture.h"
#include "debug/a1b_pose_capture.h"
#include "net/netplay.h"
#include "debug/a1c_gx_capture.h"
#include "debug/a2b_fifo_archive.h"
#include "debug/a3a_draw_attr.h"
#include "debug/a3b_camera_interp.h"
#include "debug/a3c_env_capture.h"
#include "debug/a3d_scene_coverage.h"
#include "debug/a3i_model_ownership.h"
#include "debug/a3j_model_palette.h"
#include "debug/a3k_owner_transform.h"
#include "debug/pose_capture.h"
#include "debug/pose_qualify.h"
#include "debug/pose_interp.h"
#include "debug/decoupled_present.h"
#include "debug/a3u_player_composite.h"
#include "input/input_edges.h"

#include <atomic>
#include <thread>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <format>
#include <mutex>
#include <string>

extern "C" uint32_t g_cfgFrameRate;
extern "C" volatile uint32_t g_ppcIrqPending;
// Recompiled SDK helper: publishes VI wait interval + derived delta (SDA globals).
// Must match PPC_GEN_FUNC (__restrict) — MSVC/clang-cl ABI mangles restrict into the symbol.
namespace ppc { PPC_GEN_FUNC(fn_803E19B0); }
// OSSleepTicks(OSTime ticks) (SNCP8P 0x80344200): OSSetAlarm + suspend the current thread.
namespace ppc { PPC_GEN_FUNC(fn_80344200); }

// Set while FrameLoopWait runs under --frame-rate 0 so VIGetRetraceCount can
// satisfy the EQ spin immediately (see hle_os.cpp).
// Guest fibers share one host thread, so a plain thread_local bool stays set
// after FrameLoopWait switches to another fiber. Those fibers then skip
// VIWaitNextRetrace and spin instead of sleeping, and the frame thread
// never runs again. Under Wine that switch happens; the native build
// usually leaves the frame thread on the CPU for the whole wait.
static thread_local GuestThread* s_uncappedThread = nullptr;
bool Perf_UncappedFrameWaitActive()
{
    return s_uncappedThread && s_uncappedThread == g_curThread;
}

static std::atomic<int> s_hostFpsCap{ 0 };
static uint64_t s_nextSimDeadline = 0;
static uint64_t s_lastRepeatPresent = 0;
static std::atomic<uint64_t> s_repeatN{ 0 };

void Perf_SetHostFpsCap(int cap) { s_hostFpsCap.store(std::clamp(cap, -1, 1000), std::memory_order_relaxed); }
int Perf_HostFpsCap() { return s_hostFpsCap.load(std::memory_order_relaxed); }

// ---- Unlocked frame rate (frame_rate 0): variable timestep --------------------------
//
// fn_803E19B0 publishes dt = wait / divisor, where the divisor is the SDA float
// 0x808F2D90 (60.0) and nothing else reads it. MainFrameUpdate (fn_800115BC) calls
// fn_803E19B0(obj+8) itself and hands that dt to the whole update tree. With wait
// pinned to 1, writing divisor = 1/dt before each step gives the game the real time
// the last loop took, so it runs one update + one picture per host frame.
//
// Logic that counts updates instead of using dt still runs once per host frame, as
// it already runs twice per original frame at 60. Known cases (springs) are gated by
// game time: see Perf_GuestSimSeconds and runtime/debug/spring_60.cpp.
//
// SCR_UNLOCKED_LEGACY=1 keeps the old mode: fixed 60 Hz simulation and re-Presents of
// the last picture between steps. The decoupled-present experiments need that mode.
static constexpr uint32_t kFrameDtDivisorEa = 0x808F2D90u;   // SNCP8P lbl_808F2D90
// kVarDtMin is the shortest step the game is told about: a loop faster than that would get
// more game time than wall time. PaceUnlocked never runs the loop above kMaxUnlockedHz,
// which stays a little under 1 / kVarDtMin so frame-time jitter is not clamped up.
// An uncapped limit (host_fps_cap -1) still stops at kUncappedHz for the same reason.
static constexpr float kMaxUnlockedHz = 480.0f;
static constexpr float kUncappedHz = 1000.0f;
static constexpr float kVarDtMin = 1.0f / 1050.0f;
static constexpr float kVarDtMax = 1.0f / 30.0f;   // the original game's step
static uint64_t s_varPrevTicks = 0;
static float s_varDt = 1.0f / 60.0f;      // dt the next guest step is given
static float s_lastStepDt = 1.0f / 60.0f; // dt the last guest step was given
static double s_guestSimSeconds = 0.0;    // guest thread only

bool Perf_UnlockedVariableDt()
{
    static int cached = -1;
    if (cached < 0)
    {
        const char* e = std::getenv("SCR_UNLOCKED_LEGACY");
        const bool legacy = (e && e[0] && e[0] != '0') || DecoupledPresent_Enabled();
        cached = legacy ? 0 : 1;
    }
    return g_cfgFrameRate == 0 && cached != 0;
}

double Perf_GuestSimSeconds() { return s_guestSimSeconds; }
float Perf_LastGuestDt() { return s_lastStepDt; }
float Perf_CurrentGuestDt()
{
    // FrameLoopWait writes the next step's divisor (variable: 1 / s_varDt) after the step
    // it follows, so s_varDt is the running step's dt until the next FrameLoopWait.
    if (Perf_WaitFields() == 0 && Perf_UnlockedVariableDt()) return s_varDt;
    return (float)Perf_DtFields() / 60.0f;
}

static void WriteGuestF32(uint32_t ea, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    Write32(ea, u);
}

// Host frames per second the unlocked mode aims for: host_fps_cap when set, otherwise
// the display refresh rate.
//
// With VSync on, Present(1) already holds each frame to a refresh. A second clock at the
// reported refresh fights it: the reported rate is rounded (Windows reports 59 for a
// 59.94 Hz mode), so the pacer drifts against the real refreshes and skips one now and
// then. So with VSync on only a limit below the refresh rate paces here; otherwise the
// pacer runs 10% above the refresh rate, which Present(1) always beats, as a guard for a
// swapchain that does not block (mailbox / compositor-paced presents).
//
// Never above kMaxUnlockedHz, and an unknown refresh rate falls back to 120 Hz (as the
// legacy mode does): running unpaced past kMaxUnlockedHz would run the game fast.
static float UnlockedTargetHz()
{
    const int cap = s_hostFpsCap.load(std::memory_order_relaxed);
    const float refresh = Video_DisplayRefreshHz();
    const bool knownRefresh = refresh >= 30.0f;
    if (cap < 0) return kUncappedHz;   // uncapped: only the dt-floor ceiling (VSync still blocks in Present)
    if (Video_VsyncEnabled())
    {
        if (cap > 0 && (!knownRefresh || (float)cap < refresh - 0.5f))
            return std::min((float)cap, kMaxUnlockedHz);
        return knownRefresh ? std::min(refresh * 1.1f, kMaxUnlockedHz) : kMaxUnlockedHz;
    }
    if (cap > 0) return std::min((float)cap, kMaxUnlockedHz);
    return knownRefresh ? std::min(refresh, kMaxUnlockedHz) : 120.0f;
}

// Waits part of `leftTicks`: steps of at most 1 ms (callers pump the scheduler and
// interrupts between them), stopping 200 us short to absorb wake-up lateness, and a
// yield (Windows) or a slack-length sleep (Linux) for the rest. Sleep(0) or no sleep
// at all here spun a core on Windows for the end of every wait.
static void PaceSleep(uint64_t leftTicks, uint64_t freq)
{
    const uint64_t marginTicks = freq / 5000;   // 200 us
    if (leftTicks > marginTicks)
        Platform_SleepUs((uint32_t)std::min<uint64_t>((leftTicks - marginTicks) * 1000000ull / freq, 1000));
    else
        Platform_SleepUs(0);
}

// ---- Cutscene / pacing diagnostics (SCR_CUTSCENE_DIAG=1) ---------------------------
std::atomic<uint64_t> g_diagIdleTicks{ 0 };
std::atomic<uint64_t> g_diagPaceTicks{ 0 };

bool Perf_CutsceneDiag()
{
    static const bool on = [] {
        const char* e = std::getenv("SCR_CUTSCENE_DIAG");
        return e && e[0] && e[0] != '0';
    }();
    return on;
}

static std::atomic<uint64_t> s_diagMovieBytes{ 0 }, s_diagOtherBytes{ 0 };
static std::atomic<uint64_t> s_diagMovieLastTicks{ 0 };
static std::mutex s_diagMovieMu;
static std::string s_diagMovieName;

void Perf_NoteDiscRead(const char* path, size_t bytes)
{
    if (!Perf_CutsceneDiag() || !path) return;
    const size_t len = std::strlen(path);
    const bool sfd = len >= 4 && (path[len - 4] == '.') &&
                     (path[len - 3] | 0x20) == 's' && (path[len - 2] | 0x20) == 'f' && (path[len - 1] | 0x20) == 'd';
    if (!sfd)
    {
        s_diagOtherBytes.fetch_add(bytes, std::memory_order_relaxed);
        return;
    }
    s_diagMovieBytes.fetch_add(bytes, std::memory_order_relaxed);
    s_diagMovieLastTicks.store(Platform_PerfCounter(), std::memory_order_relaxed);
    const char* slash = std::strrchr(path, '/');
    const char* bs = std::strrchr(path, '\\');
    if (bs && (!slash || bs > slash)) slash = bs;
    std::lock_guard lk(s_diagMovieMu);
    s_diagMovieName = slash ? slash + 1 : path;
}

// Pacing-wait samples (guest thread only).
static uint64_t s_diagPaceReadyTicks = 0;   // pacing wait with a guest thread READY
static uint32_t s_diagReadyBestPrio = 99;   // best (lowest number) READY priority seen
static uint32_t s_diagReadyThread = 0;      // head of that priority's run queue
static uint32_t s_diagGuestSleeps = 0, s_diagGuestSleepLate = 0;
static uint64_t s_diagGuestSleepLateTicks = 0;

static void DiagSampleReady(uint8_t* base, uint32_t sda, uint64_t ticks)
{
    if (!Perf_CutsceneDiag() || sda < 0x80000000u || sda >= 0x81800000u) return;
    const uint32_t bitmap = ld32n(base, sda + kGuestPrioMapOff);
    if (!bitmap) return;
    s_diagPaceReadyTicks += ticks;
    const uint32_t best = ppc_cntlzw(bitmap);
    if (best < s_diagReadyBestPrio)
    {
        s_diagReadyBestPrio = best;
        s_diagReadyThread = ld32n(base, kGuestRunQueueBase + best * 8u);
    }
}

// On by default (SCR_UNLOCKED_GUEST_SLEEP=0 turns it off): wait out the unlocked pacing
// period with the guest's own OSSleepTicks instead of holding the main thread RUNNING in
// a host sleep. On hardware (and in the locked modes) the main thread blocks in VIWaitNextRetrace / VIFlushAndWait
// for part of every frame and the lower-priority threads (CRI Sofdec decode, ADX,
// file system) run then. The unlocked FrameLoopWait skips those waits, so those threads
// only run when the main thread blocks on the GX thread: Sofdec cutscenes froze and
// stuttered at 240 FPS while the frame counter held steady (2026-12-20).
static bool UnlockedGuestSleep()
{
    static const bool on = [] {
        const char* e = std::getenv("SCR_UNLOCKED_GUEST_SLEEP");
        return !(e && e[0] == '0');
    }();
    return on;
}

static void GuestSleepTicks(PPCContext& ctx, uint8_t* base, uint64_t tbTicks)
{
    // Leaves every register as it was: the caller (FrameLoopWait) has already returned
    // its value in r3, and OSSleepTicks clobbers the volatile ones.
    PPCContext saved = ctx;
    ctx.r[3] = (uint32_t)(tbTicks >> 32);
    ctx.r[4] = (uint32_t)tbTicks;
    ppc::fn_80344200(ctx, base);
    ctx = saved;
}

// Holds the guest thread to the target rate. Pumps the scheduler and interrupts
// while it waits so AI DMA / AX stay fed (as the VI spins it replaces did).
static void PaceUnlocked(PPCContext& ctx, uint8_t* base)
{
    const uint64_t freq = Platform_PerfFrequency();
    const float targetHz = UnlockedTargetHz();
    uint64_t now = Platform_PerfCounter();
    if (!freq || targetHz <= 0.0f)
    {
        s_nextSimDeadline = 0;
        return;
    }
    const uint64_t period = (uint64_t)((double)freq / targetHz);
    if (!s_nextSimDeadline)
    {
        s_nextSimDeadline = now + period;
        return;
    }
    const uint32_t sda = ctx.r[13];
    const bool sdaOk = sda >= 0x80000000u && sda < 0x81800000u;
    // Guest-level sleep for all but the last 0.5 ms: other guest threads get the CPU, and
    // the decrementer alarm (scheduler-timed) resumes this thread. The host loop below
    // takes the rest, so the deadline stays as precise as before.
    if (UnlockedGuestSleep() && sdaOk && (ctx.msr & MSR_EE) &&
        (int32_t)ld32n(base, sda + kGuestSchedOff) <= 0)
    {
        const uint64_t margin = freq / 2000;
        if (s_nextSimDeadline > now + margin * 2)
        {
            const uint64_t hostLeft = s_nextSimDeadline - margin - now;
            const uint64_t tb = (uint64_t)((double)hostLeft * (double)TB_FREQ / (double)freq);
            DiagSampleReady(base, sda, 0);
            GuestSleepTicks(ctx, base, tb);
            now = Platform_PerfCounter();
            if (Perf_CutsceneDiag())
            {
                s_diagGuestSleeps++;
                if (now > s_nextSimDeadline)
                {
                    s_diagGuestSleepLate++;
                    s_diagGuestSleepLateTicks += now - s_nextSimDeadline;
                }
            }
        }
    }
    while (now < s_nextSimDeadline)
    {
        Sched_RunDue();
        Irq_Update();
        if (g_ppcIrqPending)
            ppc_check_irq(ctx, base);
        InputEdges_SamplePads();
        const uint64_t w0 = Perf_CutsceneDiag() ? Platform_PerfCounter() : 0;
        PaceSleep(s_nextSimDeadline - now, freq);   // was Sleep(0) for the last 2 ms
        now = Platform_PerfCounter();
        if (w0)
        {
            g_diagPaceTicks.fetch_add(now - w0, std::memory_order_relaxed);
            if (sdaOk) DiagSampleReady(base, sda, now - w0);
        }
    }
    s_nextSimDeadline += period;
    // Fell behind (load, heavy scene): restart from now instead of bursting to catch up.
    if (now > s_nextSimDeadline + period)
        s_nextSimDeadline = now + period;
}

// Measures the loop that just ended and stores the dt for the next guest step.
static void MeasureUnlockedDt()
{
    const uint64_t freq = Platform_PerfFrequency();
    const uint64_t now = Platform_PerfCounter();
    if (freq && s_varPrevTicks)
    {
        const float dt = (float)((double)(now - s_varPrevTicks) / (double)freq);
        s_varDt = std::clamp(dt, kVarDtMin, kVarDtMax);
    }
    s_varPrevTicks = now;
}

// Uncapped: fixed-timestep sim at 60 Hz (same as wait=1 / --60fps).
//
// VSync off: latest-frame Present at display_refresh_hz (or host_fps_cap) — not a 1000 Hz
// spam of an unchanged XFB. Guest still produces ~60 unique XFBs/s.
//
// VSync on: do NOT re-Present here. The unique-XFB path already called Present(1), which
// blocks to the *host* refresh edge. Re-Present(1) would burn another full refresh on the
// guest thread and starve AI/AX. The swapchain holds the image across subsequent refreshes
// (e.g. one 60 Hz XFB occupies two 120 Hz refreshes). Pace this window with IRQ pumps only.
//
// Audio: pump Sched_RunDue / ppc_check_irq like VI spins so AI DMA/AX stay fed mid-wait.
static void PaceUncappedHost(PPCContext& ctx, uint8_t* base)
{
    if (g_cfgFrameRate != 0) return;
    const uint64_t freq = Platform_PerfFrequency();
    if (!freq) return;

    constexpr uint32_t kSimHz = 60;
    const uint64_t simPeriod = freq / kSimHz;
    const bool vsync = Video_VsyncEnabled();
    const int presentCap = s_hostFpsCap.load(std::memory_order_relaxed);

    // Target Present cadence when VSync is off (never a hidden guest-VI 60 Hz cap):
    //   host_fps_cap > 0  → that rate
    //   else              → host display refresh (fallback 120 if unknown)
    float targetHz = 0.0f;
    if (presentCap > 0)
        targetHz = (float)presentCap;
    else
    {
        targetHz = Video_DisplayRefreshHz();
        if (targetHz < 30.0f) targetHz = 120.0f;
    }
    const uint64_t presentPeriod = freq / (uint64_t)(targetHz + 0.5f);

    uint64_t now = Platform_PerfCounter();
    if (!s_nextSimDeadline)
    {
        s_nextSimDeadline = now + simPeriod;
        return;
    }

    // A3r: guest-thread mid attempt (and A3q TRACE force-mid) even when wait is empty.
    if (DecoupledPresent_Enabled())
        DecoupledPresent_OnGuestPaceEnter(now, freq, s_nextSimDeadline);

    while (now < s_nextSimDeadline)
    {
        Sched_RunDue();
        Irq_Update();
        if (g_ppcIrqPending)
            ppc_check_irq(ctx, base);

        if (vsync)
        {
            // Hold until next sim; Present(1) already happened for this XFB.
            InputEdges_SamplePads();
            PaceSleep(s_nextSimDeadline - now, freq);
        }
        else
        {
            const bool canPresent = !s_lastRepeatPresent
                || (now - s_lastRepeatPresent) >= presentPeriod;
            if (canPresent)
            {
                if (DecoupledPresent_Enabled())
                {
                    // A3o: attempt unique mid-render; falls back to duplicate pace.
                    DecoupledPresent_OnPaceWait(now, s_nextSimDeadline, freq);
                }
                else
                {
                    // Latest completed XFB only — no new guest render between sim steps.
                    Renderer_RepeatLastXfb();
                }
                s_lastRepeatPresent = Platform_PerfCounter();
                s_repeatN.fetch_add(1, std::memory_order_relaxed);
            }
            else
            {
                // Until the next present or the next sim step, whichever comes first.
                const uint64_t waitTicks = std::min<uint64_t>(presentPeriod - (now - s_lastRepeatPresent),
                                                              s_nextSimDeadline - now);
                InputEdges_SamplePads();
                PaceSleep(waitTicks, freq);
            }
        }
        now = Platform_PerfCounter();
    }

    s_nextSimDeadline += simPeriod;
    if (now > s_nextSimDeadline + simPeriod * 2)
        s_nextSimDeadline = now + simPeriod;
}

// True guest-60 (wait=1). Frame rate 60 uses wait=1 with spring CD gate
// (runtime/debug/spring_60.cpp). SCR_GUEST_60 / --guest-60 still forces wait=1
// even if frame_rate is left at 30.
static bool Guest60Forced()
{
    static int cached = -1;
    if (cached < 0) cached = std::getenv("SCR_GUEST_60") ? 1 : 0;
    return cached != 0;
}

static uint32_t WaitFields()
{
    if (g_cfgFrameRate == 0) return 0u;
    if (g_cfgFrameRate >= 60 || Guest60Forced()) return 1u;
    return 2u;
}

extern "C" uint32_t Perf_WaitFields() { return WaitFields(); }
extern "C" uint32_t Perf_DtFields()
{
    const uint32_t w = WaitFields();
    return w == 0 ? 1u : w;
}
extern "C" bool Perf_Guest60Forced() { return Guest60Forced(); }

// Guest frame-loop helper (fn_800126EC): one call ≈ one paced game update.
// Republish wait every frame so obj+0xC / PAL force-1 stay in sync with WaitFields().
//
// Uncapped (--frame-rate 0):
//   - Skip VI EQ spin + flush/retrace waits (no 60 Hz presentation lock).
//   - Publish fixed wait=1 / dt=1/60 via E19B0 (same sim step as --60fps).
//   - PaceUncappedHost holds the guest to 60 sim Hz and re-presents between steps.
extern uint32_t g_viFieldCount;
int ThreadRun_Take(uint32_t* osContext, uint32_t* entry, uint64_t* ticks, uint32_t* n, int cap);

// Guest thread, once per FrameLoopWait (after pacing): hitch log + the per-second report.
static void CutsceneDiag_OnFrame(uint8_t* base)
{
    static uint64_t prev = 0, windowStart = 0;
    static uint32_t steps = 0, hitches = 0, hitchLogged = 0, viStart = 0;
    static uint64_t xfbStart = 0;
    static double dtSum = 0, dtMin = 1e9, dtMax = 0, frameMax = 0, worstHitch = 0;
    static double hitchMs = -1;
    if (hitchMs < 0)
    {
        const char* e = std::getenv("SCR_CUTSCENE_DIAG_HITCH_MS");
        hitchMs = (e && e[0]) ? std::max(1.0, std::atof(e)) : 25.0;
    }
    const uint64_t freq = Platform_PerfFrequency();
    const uint64_t now = Platform_PerfCounter();
    if (!freq) return;
    const double toMs = 1000.0 / (double)freq;
    if (!windowStart)
    {
        windowStart = prev = now;
        viStart = g_viFieldCount;
        xfbStart = Perf_XfbFrameIndex();
        return;
    }
    const double frameMs = (now - prev) * toMs;
    prev = now;
    const double stepDtMs = s_lastStepDt * 1000.0;
    steps++;
    dtSum += stepDtMs;
    dtMin = std::min(dtMin, stepDtMs);
    dtMax = std::max(dtMax, stepDtMs);
    frameMax = std::max(frameMax, frameMs);
    if (frameMs > hitchMs)
    {
        hitches++;
        worstHitch = std::max(worstHitch, frameMs);
        if (hitchLogged < 20)
        {
            hitchLogged++;
            LOG_INFO("cutscene-hitch: frame {} took {:.1f} ms (step dt {:.2f} ms), vi {}, xfb {}",
                     Perf_GuestFrameIndex(), frameMs, stepDtMs,
                     g_viFieldCount, Perf_XfbFrameIndex());
        }
    }
    const double winMs = (now - windowStart) * toMs;
    if (winMs < 1000.0) return;

    const double perSec = 1000.0 / winMs;
    const uint64_t pace = g_diagPaceTicks.exchange(0, std::memory_order_relaxed);
    const uint64_t xfb = Perf_XfbFrameIndex();
    const uint64_t movieBytes = s_diagMovieBytes.exchange(0, std::memory_order_relaxed);
    const uint64_t otherBytes = s_diagOtherBytes.exchange(0, std::memory_order_relaxed);
    std::string movie = "-";
    {
        const uint64_t last = s_diagMovieLastTicks.load(std::memory_order_relaxed);
        if (last && (now - last) * toMs < 3000.0)
        {
            std::lock_guard lk(s_diagMovieMu);
            movie = s_diagMovieName;
        }
    }
    LOG_INFO("cutscene-diag: {:.0f} steps/s (dt avg {:.2f} min {:.2f} max {:.2f} ms, longest frame {:.1f} ms), "
             "vi +{}, xfb +{} | pacing wait {:.0f} ms/s, READY thread starved {:.0f} ms/s (best prio {} thread {:08x}) | "
             "guest sleeps {} (late {} by {:.2f} ms avg) | hitches>{:.0f}ms {} (worst {:.1f}) | "
             "movie {} {:.0f} KiB/s, other disc {:.0f} KiB/s, frame_rate {}",
             steps * perSec, steps ? dtSum / steps : 0.0, steps ? dtMin : 0.0, dtMax, frameMax,
             g_viFieldCount - viStart, xfb - xfbStart, pace * toMs * perSec,
             s_diagPaceReadyTicks * toMs * perSec,
             s_diagReadyBestPrio == 99 ? -1 : (int)s_diagReadyBestPrio, s_diagReadyThread,
             s_diagGuestSleeps, s_diagGuestSleepLate,
             s_diagGuestSleepLate ? s_diagGuestSleepLateTicks * toMs / s_diagGuestSleepLate : 0.0,
             hitchMs, hitches, worstHitch, movie, movieBytes / 1024.0 * perSec,
             otherBytes / 1024.0 * perSec, g_cfgFrameRate);
    {
        uint32_t oc[32], ent[32], nn[32];
        uint64_t tk[32];
        const int k = ThreadRun_Take(oc, ent, tk, nn, 32);
        // Sort by run time, longest first.
        int idx[32];
        for (int i = 0; i < k; i++) idx[i] = i;
        std::sort(idx, idx + k, [&](int a, int b) { return tk[a] > tk[b]; });
        std::string line;
        for (int j = 0; j < k; j++)
        {
            const int i = idx[j];
            const bool okThread = oc[i] >= 0x80000000u && oc[i] < 0x81800000u - 0x300u;
            const int prio = okThread ? (int)ld32n(base, oc[i] + 0x2D0u) : -1;
            const int state = okThread ? (int)(ld32n(base, oc[i] + 0x2C8u) >> 16) : -1;
            line += std::format(" {:08x}(entry {:08x} p{} s{}) {:.1f}ms/x{} |", oc[i], ent[i], prio, state,
                                tk[i] * toMs * perSec, (uint32_t)(nn[i] * perSec));
        }
        LOG_INFO("cutscene-threads (run ms/s, switches/s; main excludes pacing + idle):{}", line);
    }
    windowStart = now;
    viStart = g_viFieldCount;
    xfbStart = xfb;
    steps = hitches = hitchLogged = 0;
    dtSum = 0; dtMin = 1e9; dtMax = 0; frameMax = 0; worstHitch = 0;
    s_diagPaceReadyTicks = 0;
    s_diagReadyBestPrio = 99;
    s_diagReadyThread = 0;
    s_diagGuestSleeps = s_diagGuestSleepLate = 0;
    s_diagGuestSleepLateTicks = 0;
}

PPC_OVERRIDE(FrameLoopWait)
{
    // I1: sample pads before the guest ticks so edges that arrived during the last
    // present/wait are latched before WPAD/PAD reads.
    InputEdges_SamplePads();
    const uint32_t w = WaitFields();
    const uint32_t dt = Perf_DtFields();
    const bool varDt = (w == 0) && Perf_UnlockedVariableDt();
    // Game time the step that just ran was given (variable: the dt published last loop).
    s_lastStepDt = varDt ? s_varDt : (float)dt / 60.0f;
    s_guestSimSeconds += s_lastStepDt;
    const uint32_t obj = ctx.r[3];
    if (obj) Write32(obj + 8, w == 0 ? 1u : w);
    {
        const uint32_t s0 = ctx.r[0], s3 = ctx.r[3], s4 = ctx.r[4], s5 = ctx.r[5], s6 = ctx.r[6];
        ctx.r[3] = dt == 0 ? 1u : dt;
        ppc::fn_803E19B0(ctx, base);
        ctx.r[0] = s0; ctx.r[3] = s3; ctx.r[4] = s4; ctx.r[5] = s5; ctx.r[6] = s6;
    }
    Perf_OnGuestFrameBegin();
    s_uncappedThread = (w == 0) ? g_curThread : nullptr;
    PPC_ORIGINAL(FrameLoopWait);
    s_uncappedThread = nullptr;
    MusicMod_Tick();
    if (varDt)
    {
        // MainFrameUpdate re-runs E19B0(obj+8 = 1) before the next step, so the
        // divisor written here becomes that step's dt.
        PaceUnlocked(ctx, base);
        MeasureUnlockedDt();
        WriteGuestF32(kFrameDtDivisorEa, 1.0f / s_varDt);
    }
    else if (w == 0)
        PaceUncappedHost(ctx, base);
    if (Perf_CutsceneDiag())
        CutsceneDiag_OnFrame(base);
    Perf_OnGuestFrameEnd();
}

static bool s_on = false;
bool g_perfGxTiming = [] {
    const char* e = std::getenv("SCR_GX_TIMING");
    return e && e[0] && e[0] != '0';
}();

static std::atomic<uint64_t> s_guestFrameIndex{ 0 };
static std::atomic<uint64_t> s_xfbTotal{ 0 }, s_presentTotal{ 0 };  // always-on
static std::atomic<uint64_t> s_uniquePresentedTotal{ 0 };           // XFBs presented ≥ once
static std::atomic<uint64_t> s_lastUniquePresentedXfb{ 0 };         // watermark vs s_xfbTotal
static std::atomic<uint64_t> s_guestN{ 0 }, s_presentN{ 0 }, s_xfbN{ 0 }, s_uniquePresentedN{ 0 };
static std::atomic<uint64_t> s_guestNs{ 0 }, s_presentNs{ 0 }, s_gxSyncNs{ 0 }, s_viWaitNs{ 0 };
static std::atomic<uint64_t> s_presentPrepNs{ 0 }, s_presentCallNs{ 0 };
static std::atomic<uint64_t> s_gapNs{ 0 };   // wall time between FrameLoopWait exit → next enter
static std::atomic<uint64_t> s_gapCpuNs{ 0 }; // same interval, guest-thread CPU time
static std::atomic<uint64_t> s_fifoW8{ 0 }, s_fifoW16{ 0 }, s_fifoW32{ 0 }, s_fifoNs{ 0 }, s_fifoBytes{ 0 };
static std::atomic<uint64_t> s_typedBpN{ 0 }, s_typedBpNs{ 0 }, s_typedXfN{ 0 }, s_typedXfNs{ 0 };
static std::atomic<int> s_fifoProf{ -1 };
static std::atomic<uint64_t> s_gxSyncCount{ 0 }, s_viSpinIters{ 0 };
static std::atomic<uint64_t> s_viPostSkip{ 0 }, s_viPostRun{ 0 };  // post-EQ VI barriers
static std::atomic<uint64_t> s_lastPresentNs{ 0 };
static std::atomic<uint64_t> s_presentSmoothNs{ 0 };
static std::atomic<uint32_t> s_lastXfbDraws{ 0 };
static std::atomic<uint64_t> s_gpuSmoothNs{ 0 };

// Per-thread timing (guest CPU thread / GX present path).
static thread_local uint64_t t_guest0 = 0, t_present0 = 0, t_gx0 = 0;
static thread_local uint64_t t_viSpin0 = 0;
static thread_local uint64_t t_guestEnd = 0;   // last FrameLoopWait exit (for gap)
static thread_local uint64_t t_guestCpuEnd = 0;
static thread_local bool t_viSpinning = false;
static std::atomic<uint64_t> s_liveGapNs{ 0 }, s_liveWaitNs{ 0 }, s_liveGapCpuNs{ 0 };
static thread_local uint64_t t_liveGapEnd = 0, t_liveGapCpu = 0, t_liveWait0 = 0;

static uint64_t Now() { return Platform_PerfCounter(); }

static uint64_t ThreadCpuNs()
{
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static uint64_t Freq() { return Platform_PerfFrequency(); }

std::atomic<uint8_t> g_probeGuestBlocked{ 0 };
std::atomic<uint8_t> g_probeGxBusy{ 0 };

// ------------------------------------------------------------------ GX stage profile
// See perf.h (GxStageRegion). Running totals are written only by the GX thread; each
// XFB copy closes a frame record, which the status logger takes under s_gxStageMutex.
bool g_gxStageProf = false;
namespace
{
struct GxStageFrame
{
    uint64_t busy = 0;
    uint64_t kind[kGxStageCount]{};
    uint32_t draws = 0;
    uint32_t dlCalls = 0;
};
GxStageFrame s_gxStageCur;                    // GX thread only
thread_local uint64_t t_gxBusyStart = 0;      // ticks; 0 while the GX thread is idle
std::mutex s_gxStageMutex;
std::vector<GxStageFrame> s_gxStageFrames;    // closed frames since the last log
uint64_t s_gxStageCal0Now = 0, s_gxStageCal0Pc = 0;   // region clock vs platform counter at start
}

static void GxStage_StartCalibration()
{
    s_gxStageCal0Pc = Platform_PerfCounter();
    s_gxStageCal0Now = GxStage_Now();
}

void GxStage_MarkGxThread() { t_gxStageThread = true; }

void GxStage_Add(int kind, uint64_t ticks) { s_gxStageCur.kind[kind] += ticks; }

void GxStage_NoteDraw()
{
    if (g_gxStageProf && t_gxStageThread) s_gxStageCur.draws++;
}

void GxStage_NoteDlCall()
{
    if (g_gxStageProf && t_gxStageThread) s_gxStageCur.dlCalls++;
}

void GxStage_BusyBegin()
{
    if (g_gxStageProf) t_gxBusyStart = GxStage_Now();
}

void GxStage_BusyEnd()
{
    if (!t_gxBusyStart) return;
    s_gxStageCur.busy += GxStage_Now() - t_gxBusyStart;
    t_gxBusyStart = 0;
}

void GxStage_FrameEnd()
{
    if (!g_gxStageProf || !t_gxStageThread) return;
    // Close the busy chunk in progress so this frame gets its own decode time.
    if (t_gxBusyStart)
    {
        const uint64_t now = GxStage_Now();
        s_gxStageCur.busy += now - t_gxBusyStart;
        t_gxBusyStart = now;
    }
    {
        std::lock_guard lk(s_gxStageMutex);
        if (s_gxStageFrames.size() < 16384) s_gxStageFrames.push_back(s_gxStageCur);
    }
    s_gxStageCur = {};
}

static void GxStage_Log()
{
    if (!g_gxStageProf) return;
    std::vector<GxStageFrame> f;
    {
        std::lock_guard lk(s_gxStageMutex);
        f.swap(s_gxStageFrames);
    }
    if (f.empty()) return;
    // Region-clock ticks per second, measured against the platform counter since start.
    const uint64_t pcFreq = Platform_PerfFrequency();
    const uint64_t pcNow = Platform_PerfCounter(), clkNow = GxStage_Now();
    if (!pcFreq || pcNow <= s_gxStageCal0Pc || clkNow <= s_gxStageCal0Now) return;
    const double clkPerSec =
        (double)(clkNow - s_gxStageCal0Now) * (double)pcFreq / (double)(pcNow - s_gxStageCal0Pc);
    const double toMs = 1000.0 / clkPerSec;
    auto line = [&](const char* tag, const GxStageFrame* b, size_t n) {
        double busy = 0, k[kGxStageCount]{}, draws = 0, dlCalls = 0;
        for (size_t i = 0; i < n; i++)
        {
            busy += (double)b[i].busy;
            for (int j = 0; j < kGxStageCount; j++) k[j] += (double)b[i].kind[j];
            draws += b[i].draws;
            dlCalls += b[i].dlCalls;
        }
        const double d = (double)n;
        busy = busy * toMs / d;
        for (double& v : k) v = v * toMs / d;
        double stB = 0, aParts = 0;
        for (int j = 0; j < kGxStageCount; j++) (j >= kGxStageFirstB ? stB : aParts) += k[j];
        const double stA = busy > stB ? busy - stB : 0.0;
        const double rest = stA > aParts ? stA - aParts : 0.0;
        const double dpf = draws / d;
        LOG_INFO("gx-stage {} ({} frames): busy {:.2f} ms = A {:.2f} + B {:.2f} | B share {:.0f}% | draws {:.0f} | "
                 "A {:.2f} us/draw, B {:.2f} us/draw",
                 tag, n, busy, stA, stB, busy > 0 ? 100.0 * stB / busy : 0.0, dpf,
                 dpf > 0 ? stA * 1000.0 / dpf : 0.0, dpf > 0 ? stB * 1000.0 / dpf : 0.0);
        const double dlOwn = k[kGxStageDlCheck];
        const double dlCheck = dlOwn + k[kGxStageDlLookup] + k[kGxStageDlHash] + k[kGxStageDlPrep] +
                               k[kGxStageDlStamp] + k[kGxStageDlPost];
        LOG_INFO("gx-stage {}  A: dl-check {:.2f} dl-replay {:.2f} vtx {:.2f} flush-translate {:.2f} bp {:.2f} xf {:.2f} "
                 "typed {:.2f} rest {:.2f} ms | B: xf {:.2f} cb {:.2f} geom+draw {:.2f} efb {:.2f} present {:.2f} ms",
                 tag, dlCheck, k[kGxStageDlReplay], k[kGxStageVtx], k[kGxStageFlushA], k[kGxStageBp],
                 k[kGxStageXf], k[kGxStageTyped], rest, k[kGxStageXfUp], k[kGxStageCbUp], k[kGxStageGeomDraw],
                 k[kGxStageEfb], k[kGxStagePresent]);
        const double calls = dlCalls / d;
        LOG_INFO("gx-stage {}  dl-check: {:.0f} calls | lookup {:.2f} hash {:.2f} prep {:.2f} stamp {:.2f} post {:.2f} "
                 "other {:.2f} ms | {:.2f} us/call",
                 tag, calls, k[kGxStageDlLookup], k[kGxStageDlHash], k[kGxStageDlPrep], k[kGxStageDlStamp],
                 k[kGxStageDlPost], dlOwn, calls > 0 ? dlCheck * 1000.0 / calls : 0.0);
    };
    line("all", f.data(), f.size());
    // Heaviest tenth by GX busy time: these frames set the frame rate.
    std::sort(f.begin(), f.end(), [](const GxStageFrame& a, const GxStageFrame& b) { return a.busy > b.busy; });
    const size_t heavy = std::max<size_t>(1, f.size() / 10);
    line("heavy10", f.data(), heavy);
    // Why vertex-source stamps ran this interval (gx_dl_replay.cpp, StampWhy), per frame.
    {
        extern void GxDl_TakeStampDiag(uint64_t n[5], uint64_t ticks[5], uint64_t& full, uint64_t& bytesSame,
                                       uint64_t& baseSeen, uint64_t& sameAndSeen);
        uint64_t n[5], t[5], full, same, seen, both;
        GxDl_TakeStampDiag(n, t, full, same, seen, both);
        const double d = (double)f.size();
        auto ms = [&](int i) { return (double)t[i] * toMs / d; };
        const double fd = full ? (double)full : 1.0;
        LOG_INFO("gx-stage stamps/frame: fast {:.0f} ({:.2f} ms) skipBytes {:.0f} ({:.2f}) baseMoved {:.0f} ({:.2f}) "
                 "noVert {:.0f} ({:.2f}) walk {:.0f} ({:.2f}) | full stamps: bytes same {:.0f}%, bases seen in last 4 "
                 "{:.0f}%, both {:.0f}%",
                 n[0] / d, ms(0), n[1] / d, ms(1), n[2] / d, ms(2), n[3] / d, ms(3), n[4] / d, ms(4),
                 100.0 * same / fd, 100.0 * seen / fd, 100.0 * both / fd);
    }
}

namespace
{
struct SampleSlot
{
    std::atomic<uintptr_t> ip{ 0 };
    std::atomic<uint32_t> n{ 0 };
};
SampleSlot g_samples[4096];
SampleSlot g_otherSamples[4096];
std::atomic<uint64_t> g_sampleHits{ 0 };
std::atomic<uint64_t> g_otherHits{ 0 };
std::atomic<uint64_t> g_gapHits{ 0 };
std::atomic<int> g_inGuestGap{ 0 };

// [guest: 0 running, 1 idle, 2 GX wait, 3 frame-pacing wait][GX busy], in ns
static std::atomic<uint64_t> s_ovlNs[4][2];
static void StartOverlapProbe()
{
    const char* e = std::getenv("SCR_OVERLAP_PROBE");
    if (!(e && e[0] && e[0] != '0')) return;
    static bool started = false;
    if (started) return;
    started = true;
    std::thread([] {
        uint64_t last = Now();
        for (;;)
        {
            Platform_SleepUs(100);
            const uint64_t now = Now();
            int g = g_inGuestGap.load(std::memory_order_relaxed) ? g_probeGuestBlocked.load(std::memory_order_relaxed) : 3;
            if (g > 3) g = 0;
            const int x = g_probeGxBusy.load(std::memory_order_relaxed) ? 1 : 0;
            s_ovlNs[g][x].fetch_add(now - last, std::memory_order_relaxed);
            last = now;
        }
    }).detach();
    LOG_INFO("overlap probe on (SCR_OVERLAP_PROBE)");
}
SampleSlot g_gapSamples[4096];
pthread_t g_sampleThread{};

void SampleInto(SampleSlot* table, uintptr_t ip)
{
    if (!ip) return;
    uint32_t i = (uint32_t)((ip >> 2) & 4095u);
    for (int p = 0; p < 8; p++)
    {
        SampleSlot& s = table[i];
        uintptr_t cur = s.ip.load(std::memory_order_relaxed);
        if (cur == ip)
        {
            s.n.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (cur == 0 && s.ip.compare_exchange_strong(cur, ip, std::memory_order_relaxed))
        {
            s.n.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        i = (i + 1) & 4095u;
    }
}

#if !defined(_WIN32)
void SampleHandler(int, siginfo_t*, void* ucp)
{
    if (!g_sampleThread) return;
    auto* uc = static_cast<ucontext_t*>(ucp);
    uintptr_t ip = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
    // libc syscall stubs are one shared `syscall; ret`. Sample the caller.
    if (ip && *reinterpret_cast<const uint8_t*>(ip) == 0xC3)
    {
        const uintptr_t rsp = (uintptr_t)uc->uc_mcontext.gregs[REG_RSP];
        const uintptr_t caller = *reinterpret_cast<const uintptr_t*>(rsp);
        if (caller) ip = caller;
    }
    if (pthread_self() != g_sampleThread)
    {
        // sigreturn restores uc_sigmask, so a pthread_sigmask here would be undone.
        sigaddset(&uc->uc_sigmask, SIGPROF);
        g_otherHits.fetch_add(1, std::memory_order_relaxed);
        SampleInto(g_otherSamples, ip);
        return;
    }
    g_sampleHits.fetch_add(1, std::memory_order_relaxed);
    SampleInto(g_samples, ip);
    if (g_inGuestGap.load(std::memory_order_relaxed))
    {
        g_gapHits.fetch_add(1, std::memory_order_relaxed);
        SampleInto(g_gapSamples, ip);
    }
}

void StartGuestSampler()
{
    static int once = 0;
    if (once) return;
    const char* e = std::getenv("SCR_A142_SAMPLE");
    if (!e || !e[0] || e[0] == '0') return;
    once = 1;
    // Identity is the guest thread, captured on the first frame (not the SDL
    // event thread, which is the process main thread and spends its time in ppoll).
    struct sigaction sa{};
    sa.sa_sigaction = SampleHandler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, nullptr);
    itimerval it{};
    it.it_interval.tv_usec = 5000;
    it.it_value.tv_usec = 5000;
    if (setitimer(ITIMER_PROF, &it, nullptr) != 0) return;
    LOG_INFO("A142: SIGPROF sampler on (5 ms process CPU)");
}
#else
void StartGuestSampler() {}
#endif
} // namespace

void Perf_MarkGuestThread() { g_sampleThread = pthread_self(); }

void Perf_SetEnabled(bool on)
{
    s_on = on;
    if (on)
    {
        g_perfGxTiming = true;
        StartGuestSampler();
        StartOverlapProbe();
        if (const char* e = std::getenv("SCR_GX_STAGE_PROFILE"); e && e[0] && e[0] != '0')
        {
            GxStage_StartCalibration();
            g_gxStageProf = true;
            LOG_INFO("gx stage profile on (SCR_GX_STAGE_PROFILE)");
            // The wall-clock GX timers (status-line flush, dl-mesh hash/replay/stamp ms)
            // read the system clock several times per draw and display list. That cost
            // lands inside the stage regions and inflates them, so they stay off here
            // unless SCR_GX_TIMING=1 asks for both.
            const char* gt = std::getenv("SCR_GX_TIMING");
            if (!(gt && gt[0] && gt[0] != '0'))
            {
                g_perfGxTiming = false;
                LOG_INFO("gx stage profile: wall-clock GX timers off (status line flush off, dl-mesh ms 0); "
                         "SCR_GX_TIMING=1 keeps them");
            }
        }
    }
}
bool Perf_Enabled() { return s_on; }

bool Perf_FifoProfEnabled()
{
    if (s_fifoProf.load(std::memory_order_relaxed) < 0)
    {
        const char* e = std::getenv("SCR_A142_GUEST_FIFO_PROF");
        s_fifoProf.store((e && e[0] && e[0] != '0') ? 1 : 0, std::memory_order_relaxed);
    }
    return s_fifoProf.load(std::memory_order_relaxed) != 0;
}

void Perf_NoteFifoWrite(int nbytes, uint64_t ns)
{
    if (nbytes == 1) s_fifoW8.fetch_add(1, std::memory_order_relaxed);
    else if (nbytes == 2) s_fifoW16.fetch_add(1, std::memory_order_relaxed);
    else s_fifoW32.fetch_add(1, std::memory_order_relaxed);
    s_fifoBytes.fetch_add((uint64_t)nbytes, std::memory_order_relaxed);
    s_fifoNs.fetch_add(ns, std::memory_order_relaxed);
}

void Perf_NoteTypedEnqueue(int isBp, uint64_t ns)
{
    if (isBp)
    {
        s_typedBpN.fetch_add(1, std::memory_order_relaxed);
        s_typedBpNs.fetch_add(ns, std::memory_order_relaxed);
    }
    else
    {
        s_typedXfN.fetch_add(1, std::memory_order_relaxed);
        s_typedXfNs.fetch_add(ns, std::memory_order_relaxed);
    }
}

void Perf_OnGuestFrameBegin()
{
    const uint64_t liveNow = Now();
    if (t_liveGapEnd)
    {
        s_liveGapNs.fetch_add(liveNow - t_liveGapEnd, std::memory_order_relaxed);
        if (t_liveGapCpu)
            s_liveGapCpuNs.fetch_add(ThreadCpuNs() - t_liveGapCpu, std::memory_order_relaxed);
    }
    t_liveWait0 = liveNow;
    if (!s_on) return;
    const uint64_t now = Now();
    if (t_guestEnd)
    {
        s_gapNs.fetch_add(now - t_guestEnd, std::memory_order_relaxed);
        if (t_guestCpuEnd)
            s_gapCpuNs.fetch_add(ThreadCpuNs() - t_guestCpuEnd, std::memory_order_relaxed);
    }
    t_guest0 = now;
    g_inGuestGap.store(0, std::memory_order_relaxed);
}

void Perf_TakeLiveFrameNs(uint64_t& gapNs, uint64_t& waitNs, uint64_t& gapCpuNs)
{
    gapNs = s_liveGapNs.exchange(0, std::memory_order_relaxed);
    waitNs = s_liveWaitNs.exchange(0, std::memory_order_relaxed);
    gapCpuNs = s_liveGapCpuNs.exchange(0, std::memory_order_relaxed);
}

void Perf_OnGuestFrameEnd()
{
    s_guestFrameIndex.fetch_add(1, std::memory_order_relaxed);
    {
        const uint64_t liveNow = Now();
        if (t_liveWait0)
            s_liveWaitNs.fetch_add(liveNow - t_liveWait0, std::memory_order_relaxed);
        t_liveWait0 = 0;
        t_liveGapEnd = liveNow;
        t_liveGapCpu = ThreadCpuNs();
    }
    A1b_OnSimFrameEnd();  // no-op unless SCR_A1B_POSE_CAPTURE=1
    A1c_OnSimFrameEnd();  // no-op unless SCR_A1C_GX_CAPTURE=1
    A2b_OnSimFrameEnd();  // no-op unless SCR_A2B_FIFO_CAPTURE=1
    A3a_OnSimFrameEnd();  // no-op unless SCR_A3A_DRAW_ATTR=1
    A3b_OnSimFrameEnd();  // no-op unless SCR_A3B_CAMERA_INTERP=1
    Netplay_OnSimFrameEnd();  // no-op unless [Netplay] mode / SCR_NET_MODE is host or join
    if (!s_on || !t_guest0) return;
    const uint64_t now = Now();
    s_guestNs.fetch_add(now - t_guest0, std::memory_order_relaxed);
    s_guestN.fetch_add(1, std::memory_order_relaxed);
    t_guest0 = 0;
    t_guestEnd = now;
    t_guestCpuEnd = ThreadCpuNs();
    g_inGuestGap.store(1, std::memory_order_relaxed);
}

uint64_t Perf_GuestFrameIndex()
{
    return s_guestFrameIndex.load(std::memory_order_relaxed);
}

uint64_t Perf_XfbFrameIndex()
{
    return s_xfbTotal.load(std::memory_order_relaxed);
}

uint64_t Perf_PresentFrameIndex()
{
    return s_presentTotal.load(std::memory_order_relaxed);
}

uint64_t Perf_UniqueFramesPresentedIndex()
{
    return s_uniquePresentedTotal.load(std::memory_order_relaxed);
}

void Perf_OnViSpinSample(bool spinning)
{
    if (!s_on) return;
    if (spinning)
    {
        s_viSpinIters.fetch_add(1, std::memory_order_relaxed);
        if (!t_viSpinning)
        {
            t_viSpinning = true;
            t_viSpin0 = Now();
        }
    }
    else if (t_viSpinning)
    {
        s_viWaitNs.fetch_add(Now() - t_viSpin0, std::memory_order_relaxed);
        t_viSpinning = false;
        t_viSpin0 = 0;
    }
}

void Perf_OnViPostWaitSample(bool skipped)
{
    if (!s_on) return;
    if (skipped) s_viPostSkip.fetch_add(1, std::memory_order_relaxed);
    else s_viPostRun.fetch_add(1, std::memory_order_relaxed);
}

void Perf_OnGxSyncBegin()
{
    if (!s_on) return;
    t_gx0 = Now();
}

void Perf_OnGxSyncEnd()
{
    if (!s_on || !t_gx0) return;
    s_gxSyncNs.fetch_add(Now() - t_gx0, std::memory_order_relaxed);
    s_gxSyncCount.fetch_add(1, std::memory_order_relaxed);
    t_gx0 = 0;
}

void Perf_NotePresentSplit(uint64_t prepNs, uint64_t presentCallNs)
{
    if (!s_on) return;
    s_presentPrepNs.fetch_add(prepNs, std::memory_order_relaxed);
    s_presentCallNs.fetch_add(presentCallNs, std::memory_order_relaxed);
}

// Frame-time spikes between unique presented frames, for the status line: the longest
// interval, intervals over twice the running average (a visible stutter at any rate)
// and over 25 ms (a hitch at 60+). Written by the presenting thread only.
static std::atomic<uint64_t> s_spikeWorstNs{ 0 }, s_spikeLongN{ 0 }, s_spikeHitchN{ 0 };
static uint64_t s_spikeLastNs = 0, s_spikeAvgNs = 0;
static void NoteUniqueFrameInterval(uint64_t now)
{
    const uint64_t last = s_spikeLastNs;
    s_spikeLastNs = now;
    if (!last) return;
    const uint64_t dt = now - last;
    if (dt > 2'000'000'000ull) { s_spikeAvgNs = 0; return; }   // a pause, a load screen, a breakpoint
    if (dt > s_spikeWorstNs.load(std::memory_order_relaxed)) s_spikeWorstNs.store(dt, std::memory_order_relaxed);
    if (s_spikeAvgNs && dt > 2 * s_spikeAvgNs && dt > 4'000'000ull) s_spikeLongN.fetch_add(1, std::memory_order_relaxed);
    if (dt > 25'000'000ull) s_spikeHitchN.fetch_add(1, std::memory_order_relaxed);
    s_spikeAvgNs = s_spikeAvgNs ? (s_spikeAvgNs * 31 + dt) / 32 : dt;
}

void Perf_TakeFrameSpikes(double& worstMs, uint64_t& longN, uint64_t& hitchN)
{
    worstMs = s_spikeWorstNs.exchange(0, std::memory_order_relaxed) / 1e6;
    longN = s_spikeLongN.exchange(0, std::memory_order_relaxed);
    hitchN = s_spikeHitchN.exchange(0, std::memory_order_relaxed);
}

void Perf_OnPresentBegin()
{
    // Always sample Present duration for the FPS overlay (cheap wall clock).
    t_present0 = Now();
}

void Perf_OnPresentEnd()
{
    if (!t_present0) return;
    const uint64_t dt = Now() - t_present0;
    t_present0 = 0;
    // Coordinate uncapped latest-frame pacing with guest XFB Presents so total
    // present_calls track display_refresh_hz (not display_hz + sim_hz).
    s_lastRepeatPresent = Now();
    s_lastPresentNs.store(dt, std::memory_order_relaxed);
    uint64_t prev = s_presentSmoothNs.load(std::memory_order_relaxed);
    const uint64_t next = prev ? (prev * 7 + dt) / 8 : dt;
    s_presentSmoothNs.store(next, std::memory_order_relaxed);
    s_presentTotal.fetch_add(1, std::memory_order_relaxed);
    // Count each new XFB the first time any Present shows it (not every re-Present).
    {
        const uint64_t xfb = s_xfbTotal.load(std::memory_order_acquire);
        uint64_t prev = s_lastUniquePresentedXfb.load(std::memory_order_relaxed);
        while (xfb > prev)
        {
            if (s_lastUniquePresentedXfb.compare_exchange_weak(prev, xfb, std::memory_order_acq_rel))
            {
                const uint64_t n = xfb - prev;
                NoteUniqueFrameInterval(s_lastRepeatPresent);
                s_uniquePresentedTotal.fetch_add(n, std::memory_order_relaxed);
                if (s_on)
                    s_uniquePresentedN.fetch_add(n, std::memory_order_relaxed);
                break;
            }
        }
    }
    if (!s_on) return;
    s_presentNs.fetch_add(dt, std::memory_order_relaxed);
    s_presentN.fetch_add(1, std::memory_order_relaxed);
}

static int A151Trace()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A151_TRACE");
        s = (e && e[0] == '1') ? 1 : 0;
    }
    return s;
}
static uint32_t s_viSinceXfb = 0;
static uint32_t s_fieldHist[9]{};
static uint32_t s_viPcIdle = 0, s_viPcOther = 0;

// A152: VIWaitNextRetrace / OSSleepThread by return address (gap vs in-FrameLoopWait).
struct ViWaitLrSlot
{
    uint32_t lr = 0;
    uint64_t n = 0;
    uint64_t ns = 0;
    uint64_t gapN = 0;
    uint64_t gapNs = 0;
};
static constexpr int kViWaitLrSlots = 12;
static ViWaitLrSlot s_viWaitLr[kViWaitLrSlots];

static void NoteLrSlot(ViWaitLrSlot* slots, int nslots, uint32_t lr, uint64_t dt, int inGap)
{
    int free = -1;
    for (int i = 0; i < nslots; i++)
    {
        if (slots[i].lr == lr)
        {
            slots[i].n++;
            slots[i].ns += dt;
            if (inGap) { slots[i].gapN++; slots[i].gapNs += dt; }
            return;
        }
        if (free < 0 && slots[i].lr == 0) free = i;
    }
    if (free >= 0)
    {
        slots[free].lr = lr;
        slots[free].n = 1;
        slots[free].ns = dt;
        if (inGap) { slots[free].gapN = 1; slots[free].gapNs = dt; }
    }
}

// Nested enter/exit so VIWait → OSSleepThread does not clobber peer fibers' timing.
static constexpr int kWaitDepth = 4;
struct WaitFrame { uint32_t lr; uint64_t t0; int inGap; };
static thread_local WaitFrame t_viStack[kWaitDepth];
static thread_local int t_viDepth = 0;
static thread_local WaitFrame t_sleepStack[kWaitDepth];
static thread_local int t_sleepDepth = 0;
static ViWaitLrSlot s_osSleepLr[kViWaitLrSlots];
static ViWaitLrSlot s_osResumeLr[kViWaitLrSlots];
static ViWaitLrSlot s_osWakeLr[kViWaitLrSlots];
static ViWaitLrSlot s_eventSetLr[kViWaitLrSlots];
static ViWaitLrSlot s_eventWaitLr[kViWaitLrSlots];

void Perf_OnViWaitEnter(uint32_t lr)
{
    if (!A151Trace()) return;
    if (t_viDepth >= kWaitDepth) return;
    t_viStack[t_viDepth++] = { lr, Now(), g_inGuestGap.load(std::memory_order_relaxed) };
}

void Perf_OnViWaitExit()
{
    if (!A151Trace() || t_viDepth <= 0) return;
    const WaitFrame f = t_viStack[--t_viDepth];
    NoteLrSlot(s_viWaitLr, kViWaitLrSlots, f.lr, Now() - f.t0, f.inGap);
}

void Perf_OnOsSleepEnter(uint32_t lr)
{
    if (!A151Trace()) return;
    if (t_sleepDepth >= kWaitDepth) return;
    t_sleepStack[t_sleepDepth++] = { lr, Now(), g_inGuestGap.load(std::memory_order_relaxed) };
}

void Perf_OnOsSleepExit()
{
    if (!A151Trace() || t_sleepDepth <= 0) return;
    const WaitFrame f = t_sleepStack[--t_sleepDepth];
    // Skip VIWait's own sleep (lr 80353388) — already in A152-viwait.
    if (f.lr == 0x80353388u) return;
    NoteLrSlot(s_osSleepLr, kViWaitLrSlots, f.lr, Now() - f.t0, f.inGap);
}

void Perf_OnOsResumeEnter(uint32_t lr)
{
    if (!A151Trace()) return;
    // Instant sample (Resume itself is short); gap bit only.
    NoteLrSlot(s_osResumeLr, kViWaitLrSlots, lr, 0,
               g_inGuestGap.load(std::memory_order_relaxed));
}

void Perf_OnOsWakeEnter(uint32_t lr)
{
    if (!A151Trace()) return;
    // Idle wakeup storm is counted elsewhere; only non-idle Signal/Wake LRs.
    if (lr >= 0x803EBF3Cu && lr < 0x803EBF54u) return;
    NoteLrSlot(s_osWakeLr, kViWaitLrSlots, lr, 0,
               g_inGuestGap.load(std::memory_order_relaxed));
}

void Perf_OnEventSetEnter(uint32_t lr)
{
    if (!A151Trace()) return;
    NoteLrSlot(s_eventSetLr, kViWaitLrSlots, lr, 0,
               g_inGuestGap.load(std::memory_order_relaxed));
}

void Perf_OnEventWaitEnter(uint32_t lr)
{
    if (!A151Trace()) return;
    NoteLrSlot(s_eventWaitLr, kViWaitLrSlots, lr, 0,
               g_inGuestGap.load(std::memory_order_relaxed));
}

void Perf_OnViField()
{
    if (!A151Trace() || !g_base) return;
    s_viSinceXfb++;
    const uint32_t ctxEa = Read32(0x800000D4u);
    const uint32_t pc = ctxEa ? Read32(ctxEa + 0x198u) : 0;
    if (pc >= 0x803EBF3Cu && pc < 0x803EBF54u) s_viPcIdle++;
    else s_viPcOther++;
}

void Perf_OnXfbCopy()
{
    if (A151Trace())
    {
        uint32_t n = s_viSinceXfb;
        if (n > 8) n = 8;
        s_fieldHist[n]++;
        s_viSinceXfb = 0;
    }
    s_xfbTotal.fetch_add(1, std::memory_order_relaxed);
    A1_OnXfbCopy();   // no-op unless SCR_A1_XF_CAPTURE=1
    A1b_OnXfbCopy();  // no-op unless SCR_A1B_POSE_CAPTURE=1
    A1c_OnXfbCopy();  // no-op unless SCR_A1C_GX_CAPTURE=1
    A2b_OnXfbCopy();  // no-op unless SCR_A2B_FIFO_CAPTURE=1
    A3a_OnXfbCopy();  // no-op unless SCR_A3A_DRAW_ATTR=1 (also drains A3i when A3a on)
    A3i_OnXfbCopyStandalone();  // drains A3i when enabled without A3a
    A3j_OnXfbCopyStandalone();  // drains A3j when enabled without A3a
    A3k_OnXfbCopyStandalone();  // drains A3k when enabled without A3a
    PoseCapture_OnXfb();  // no-op unless SCR_POSE_CAPTURE/QUALIFY/INTERP
    PoseQualify_OnXfb();  // no-op unless SCR_POSE_QUALIFY=1
    PoseInterp_OnXfb();   // no-op unless SCR_POSE_INTERP=1
    A3u_OnXfb();          // no-op unless SCR_A3U_PLAYER_COMPOSITE/AUDIT
    DecoupledPresent_OnXfb();  // no-op unless SCR_DECOUPLED_PRESENT=1
    A3b_OnXfbCopy();  // no-op unless SCR_A3B_CAMERA_INTERP=1
    A3c_OnXfbCopy();  // no-op unless SCR_A3C_ENV_CAPTURE/INTERP=1
    A3d_OnXfbCopy();  // no-op unless SCR_A3D_SCENE_COVERAGE=1
    if (!s_on) return;
    s_xfbN.fetch_add(1, std::memory_order_relaxed);
}

void Perf_NoteXfbDraws(uint32_t draws)
{
    s_lastXfbDraws.store(draws, std::memory_order_relaxed);
}

float Perf_LastPresentMs()
{
    const uint64_t freq = Freq();
    if (!freq) return 0.0f;
    return (float)(s_lastPresentNs.load(std::memory_order_relaxed) * 1000.0 / (double)freq);
}

float Perf_PresentMsSmooth()
{
    const uint64_t freq = Freq();
    if (!freq) return 0.0f;
    return (float)(s_presentSmoothNs.load(std::memory_order_relaxed) * 1000.0 / (double)freq);
}

uint32_t Perf_LastXfbDraws()
{
    return s_lastXfbDraws.load(std::memory_order_relaxed);
}

void Perf_NoteGpuNs(uint64_t gpuNs)
{
    uint64_t prev = s_gpuSmoothNs.load(std::memory_order_relaxed);
    const uint64_t next = prev ? (prev * 7 + gpuNs) / 8 : gpuNs;
    s_gpuSmoothNs.store(next, std::memory_order_relaxed);
}

float Perf_GpuMsSmooth()
{
    return (float)(s_gpuSmoothNs.load(std::memory_order_relaxed) / 1.0e6);
}

void Perf_LogStatus(double secs)
{
    if (!s_on || secs <= 0.0) return;
    const double inv = 1.0 / secs;
    const double nsToMs = 1000.0 / (double)Freq();

    uint64_t guestN = s_guestN.exchange(0);
    uint64_t presentN = s_presentN.exchange(0);
    uint64_t xfbN = s_xfbN.exchange(0);
    uint64_t uniquePresN = s_uniquePresentedN.exchange(0);
    uint64_t guestNs = s_guestNs.exchange(0);
    uint64_t presentNs = s_presentNs.exchange(0);
    uint64_t presentPrepNs = s_presentPrepNs.exchange(0);
    uint64_t presentCallNs = s_presentCallNs.exchange(0);
    uint64_t gxNs = s_gxSyncNs.exchange(0);
    uint64_t viNs = s_viWaitNs.exchange(0);
    uint64_t gapNs = s_gapNs.exchange(0);
    uint64_t gapCpuNs = s_gapCpuNs.exchange(0);
    uint64_t fifoW8 = s_fifoW8.exchange(0), fifoW16 = s_fifoW16.exchange(0), fifoW32 = s_fifoW32.exchange(0);
    uint64_t fifoNs = s_fifoNs.exchange(0), fifoBytes = s_fifoBytes.exchange(0);
    uint64_t typedBpN = s_typedBpN.exchange(0), typedBpNs = s_typedBpNs.exchange(0);
    uint64_t typedXfN = s_typedXfN.exchange(0), typedXfNs = s_typedXfNs.exchange(0);
    uint64_t gxCnt = s_gxSyncCount.exchange(0);
    uint64_t viIters = s_viSpinIters.exchange(0);
    uint64_t viPostSkip = s_viPostSkip.exchange(0);
    uint64_t viPostRun = s_viPostRun.exchange(0);
    uint64_t repeatN = s_repeatN.exchange(0);

    double guestHz = guestN * inv;       // simulation steps (FrameLoopWait)
    double presentHz = presentN * inv;   // all Present() including re-presents
    double xfbHz = xfbN * inv;           // guest XFB copies
    Render_NotePlaybackRate((float)xfbHz, Perf_LastXfbDraws());
    double uniquePresHz = uniquePresN * inv; // first Present per XFB only
    double repeatHz = repeatN * inv;
    // guestN begins counted this window; gap samples are N-1 ≈ N for large N
    double guestMs = guestN ? (guestNs * nsToMs) / guestN : 0;
    double gapMs = guestN ? (gapNs * nsToMs) / guestN : 0;
    double presentMs = presentN ? (presentNs * nsToMs) / presentN : 0;
    double gxMs = gxCnt ? (gxNs * nsToMs) / gxCnt : 0;
    double viMsTot = viNs * nsToMs;
    double viMsPerGuest = guestN ? viMsTot / guestN : 0;

    LOG_INFO("perf: simulation_hz {:.1f} ({:.2f} ms in-wait + {:.2f} ms gap), unique_xfb {:.1f}, "
             "unique_frames_presented {:.1f}, present_calls {:.1f} (repeat {:.1f}, {:.2f} ms), "
             "display_refresh_hz {:.0f}, vsync={}, VI-wait {:.2f} ms/sim ({} spins/interval), "
             "VI-post skip/run {}/{}, GX-sync {:.2f} ms x{}, GPU blit {:.2f} ms, "
             "draws/xfb {}, RSS {} MiB",
             guestHz, guestMs, gapMs, xfbHz, uniquePresHz, presentHz, repeatHz, presentMs,
             Video_DisplayRefreshHz(), g_videoConfig.vsync ? "on" : "off",
             viMsPerGuest, viIters, viPostSkip, viPostRun, gxMs, gxCnt,
             Perf_GpuMsSmooth(), Perf_LastXfbDraws(), Platform_ProcessRssMb());
    uint64_t idleNs[IDLE_CAUSE_COUNT], idleN[IDLE_CAUSE_COUNT];
    Sched_TakeIdleStats(idleNs, idleN);
    if (guestN)
    {
        // Guest idle: every guest thread blocked, split by the interrupt that ended it.
        // gx_finish/gx_token: waiting on the GX thread (draw done / draw sync).
        char idleBuf[512];
        int len = 0;
        uint64_t idleTot = 0;
        for (int i = 0; i < IDLE_CAUSE_COUNT; i++) idleTot += idleNs[i];
        for (int i = 0; i < IDLE_CAUSE_COUNT && len < (int)sizeof(idleBuf) - 64; i++)
            if (idleN[i])
                len += snprintf(idleBuf + len, sizeof(idleBuf) - len, " %s %.2f ms x%.2f",
                                g_schedIdleCauseNames[i], idleNs[i] * 1e-6 / guestN, (double)idleN[i] / guestN);
        idleBuf[len] = 0;
        LOG_INFO("idle-wait: {:.2f} ms/frame |{}", idleTot * 1e-6 / guestN, idleBuf);
        {
            uint64_t o[4][2];
            uint64_t ot = 0;
            for (int g = 0; g < 4; g++)
                for (int x = 0; x < 2; x++)
                    ot += (o[g][x] = s_ovlNs[g][x].exchange(0, std::memory_order_relaxed));
            // Now() ticks, as the gap counters
            auto ms = [&](uint64_t t) { return t * nsToMs / guestN; };
            if (ot)
                LOG_INFO("overlap: guest+gx {:.2f} | guest only (gx idle) {:.2f} | gx only, guest idle {:.2f} | "
                         "gx only, guest in GX sync {:.2f} | both idle {:.2f} | pacing wait gx busy/idle {:.2f}/{:.2f} ms/frame",
                         ms(o[0][1]), ms(o[0][0]), ms(o[1][1]), ms(o[2][1]), ms(o[1][0] + o[2][0]), ms(o[3][1]), ms(o[3][0]));
        }
        GxStage_Log();
        // otherInWait is FrameLoopWait minus the VIGetRetraceCount equal-count spin.
        // On the heavy path the spin is 0 and otherInWait is the pad to the next
        // VI field: gap + in-wait lands on 3 fields (50 ms) once the gap passes 33.3 ms.
        const double per = (double)guestN;
        LOG_INFO("A150-wait: inWaitMs={:.2f} viSpinMs={:.2f} otherInWaitMs={:.2f} "
                 "gapWallMs={:.2f} gapCpuMs={:.2f}",
                 guestMs, viMsPerGuest, guestMs - viMsPerGuest, gapMs,
                 (gapCpuNs * nsToMs) / per);
        if (A151Trace())
        {
            extern void GuestWake_Take(uint64_t& n, uint64_t& idle, uint64_t& empty, uint64_t& sel);
            extern void VkGx_GpuTiming(uint64_t& drawNs, uint32_t& drawN, uint64_t& efbNs, uint32_t& efbN,
                                       uint64_t& presentNs, uint32_t& presentN);
            uint64_t wn, wi, we, ws;
            GuestWake_Take(wn, wi, we, ws);
            static uint64_t prevDrawNs, prevEfbNs, prevPresNs;
            static uint32_t prevDrawN, prevEfbN, prevPresN;
            uint64_t drawNs, efbNs, presNs;
            uint32_t drawN, efbN, presN;
            VkGx_GpuTiming(drawNs, drawN, efbNs, efbN, presNs, presN);
            const double xfb = xfbN ? (double)xfbN : 1.0;
            const double dDraw = (double)(drawNs - prevDrawNs);
            const double dEfb = (double)(efbNs - prevEfbNs);
            const double dPres = (double)(presNs - prevPresNs);
            const uint32_t nd = drawN - prevDrawN, ne = efbN - prevEfbN, np = presN - prevPresN;
            prevDrawNs = drawNs; prevEfbNs = efbNs; prevPresNs = presNs;
            prevDrawN = drawN; prevEfbN = efbN; prevPresN = presN;
            {
                uint32_t ent[8]{};
                uint64_t ns[8]{};
                uint32_t nn[8]{};
                extern void ThreadSlice_Take(uint32_t*, uint64_t*, uint32_t*, int);
                ThreadSlice_Take(ent, ns, nn, 8);
                for (int a = 0; a < 8; a++)
                    for (int b = a + 1; b < 8; b++)
                        if (ns[b] > ns[a])
                        {
                            std::swap(ns[a], ns[b]);
                            std::swap(ent[a], ent[b]);
                            std::swap(nn[a], nn[b]);
                        }
                uint64_t tot = 0;
                for (uint64_t v : ns) tot += v;
                std::string slices;
                for (int i = 0; i < 8; i++)
                    if (ent[i])
                        slices += std::format(" {}={:.1f}ms/x{} ",
                                              ent[i] ? std::format("{:08x}", ent[i]) : "main",
                                              tot ? (ns[i] / 1e6) : 0.0, nn[i]);
                LOG_INFO("A151-threads:{}", slices.empty() ? " none" : slices);
            }
            LOG_INFO("A151: fields/xfb hist 0={} 1={} 2={} 3={} 4+={} | VI-pc idle {} other {} | "
                     "wakeup n={} idleCaller={} empty={} select={} | "
                     "gpuDraw {:.2f} ms/xfb (n={}) gpuEfb {:.2f} (n={}) gpuPresent {:.2f} (n={})",
                     s_fieldHist[0], s_fieldHist[1], s_fieldHist[2], s_fieldHist[3],
                     s_fieldHist[4] + s_fieldHist[5] + s_fieldHist[6] + s_fieldHist[7] + s_fieldHist[8],
                     s_viPcIdle, s_viPcOther, wn, wi, we, ws,
                     nd ? (dDraw / 1e6) / xfb : 0.0, nd,
                     ne ? (dEfb / 1e6) / xfb : 0.0, ne,
                     np ? (dPres / 1e6) / xfb : 0.0, np);
            {
                const double invFreq = Freq() ? (1000.0 / (double)Freq()) : 0.0;
                auto dump = [&](const char* tag, ViWaitLrSlot* src) {
                    ViWaitLrSlot top[kViWaitLrSlots];
                    std::memcpy(top, src, sizeof(top));
                    std::memset(src, 0, sizeof(ViWaitLrSlot) * kViWaitLrSlots);
                    for (int a = 0; a < kViWaitLrSlots; a++)
                        for (int b = a + 1; b < kViWaitLrSlots; b++)
                            if (top[b].gapNs > top[a].gapNs ||
                                (top[b].gapNs == top[a].gapNs && top[b].ns > top[a].ns))
                                std::swap(top[a], top[b]);
                    std::string line;
                    for (int i = 0; i < 6; i++)
                    {
                        if (!top[i].lr) continue;
                        line += std::format(" lr={:08x} n={} {:.1f}ms gapN={} gapMs={:.1f}",
                                            top[i].lr, top[i].n, top[i].ns * invFreq,
                                            top[i].gapN, top[i].gapNs * invFreq);
                    }
                    LOG_INFO("{}:{}", tag, line.empty() ? " none" : line);
                };
                dump("A152-viwait", s_viWaitLr);
                dump("A152-sleep", s_osSleepLr);
                dump("A153-resume", s_osResumeLr);
                dump("A155-wake", s_osWakeLr);
                dump("A155-set", s_eventSetLr);
                dump("A155-ewait", s_eventWaitLr);
                std::memset(s_osWakeLr, 0, sizeof(s_osWakeLr));
                std::memset(s_eventSetLr, 0, sizeof(s_eventSetLr));
                std::memset(s_eventWaitLr, 0, sizeof(s_eventWaitLr));
            }
            std::memset(s_fieldHist, 0, sizeof(s_fieldHist));
            s_viPcIdle = s_viPcOther = 0;
        }
    }
    if (guestN)
    {
        extern void GuestSelect_LogWindow(uint64_t guestFrames);
        GuestSelect_LogWindow(guestN);
        const double per = (double)guestN;
        LOG_INFO("A142-guest: gapWallMs={:.2f} gapCpuMs={:.2f} fifoMs={:.2f} "
                 "w8={} w16={} w32={} fifoB={} typedBp={} typedBpMs={:.2f} typedXf={} typedXfMs={:.2f}",
                 (gapNs * nsToMs) / per, (gapCpuNs * nsToMs) / per, (fifoNs * nsToMs) / per,
                 fifoW8 / (uint64_t)guestN, fifoW16 / (uint64_t)guestN, fifoW32 / (uint64_t)guestN,
                 fifoBytes / (uint64_t)guestN, typedBpN / (uint64_t)guestN, (typedBpNs * nsToMs) / per,
                 typedXfN / (uint64_t)guestN, (typedXfNs * nsToMs) / per);
    }
    if (g_sampleHits.load(std::memory_order_relaxed))
    {
        struct Row { uintptr_t ip; uint32_t n; };
        constexpr int kTop = 48;
        Row top[kTop]{};
        for (auto& s : g_samples)
        {
            const uint32_t n = s.n.load(std::memory_order_relaxed);
            const uintptr_t ip = s.ip.load(std::memory_order_relaxed);
            if (!n || !ip) continue;
            for (int i = 0; i < kTop; i++)
            {
                if (n > top[i].n)
                {
                    for (int j = kTop - 1; j > i; j--) top[j] = top[j - 1];
                    top[i] = { ip, n };
                    break;
                }
            }
        }
        std::ofstream out("/tmp/a142_samples.txt", std::ios::app);
        if (!std::ifstream("/tmp/a142_maps.txt"))
        {
            std::ifstream maps("/proc/self/maps");
            std::ofstream mo("/tmp/a142_maps.txt");
            mo << maps.rdbuf();
        }
        if (out)
        {
            out << "window draws " << s_lastXfbDraws.load() << " hits " << g_sampleHits.load()
                << " other " << g_otherHits.load() << "\n";
            for (const auto& r : top)
                if (r.n) out << std::hex << r.ip << std::dec << " " << r.n << "\n";
            Row otop[kTop]{};
            for (auto& s : g_otherSamples)
            {
                const uint32_t n = s.n.load(std::memory_order_relaxed);
                const uintptr_t ip = s.ip.load(std::memory_order_relaxed);
                if (!n || !ip) continue;
                for (int i = 0; i < kTop; i++)
                {
                    if (n > otop[i].n)
                    {
                        for (int j = kTop - 1; j > i; j--) otop[j] = otop[j - 1];
                        otop[i] = { ip, n };
                        break;
                    }
                }
            }
            out << "other-top\n";
            for (const auto& r : otop)
                if (r.n) out << std::hex << r.ip << std::dec << " " << r.n << "\n";
            Row gtop[kTop]{};
            for (auto& s : g_gapSamples)
            {
                const uint32_t n = s.n.load(std::memory_order_relaxed);
                const uintptr_t ip = s.ip.load(std::memory_order_relaxed);
                if (!n || !ip) continue;
                for (int i = 0; i < kTop; i++)
                {
                    if (n > gtop[i].n)
                    {
                        for (int j = kTop - 1; j > i; j--) gtop[j] = gtop[j - 1];
                        gtop[i] = { ip, n };
                        break;
                    }
                }
            }
            out << "gap-top hits " << g_gapHits.load() << "\n";
            for (const auto& r : gtop)
                if (r.n) out << std::hex << r.ip << std::dec << " " << r.n << "\n";
            for (auto& s : g_samples) { s.n.store(0); s.ip.store(0); }
            for (auto& s : g_otherSamples) { s.n.store(0); s.ip.store(0); }
            for (auto& s : g_gapSamples) { s.n.store(0); s.ip.store(0); }
            g_sampleHits.store(0);
            g_otherHits.store(0);
            g_gapHits.store(0);
            GxCpuSample_Dump(s_lastXfbDraws.load());
        }
    }
    if (presentN && (presentPrepNs || presentCallNs))
    {
        LOG_INFO("perf: present_split prep {:.2f} ms + Present() {:.2f} ms (n={})",
                 (presentPrepNs * nsToMs) / presentN, (presentCallNs * nsToMs) / presentN, presentN);
    }
    {
        uint64_t vHits = 0, vMiss = 0, vBytes = 0, vEvict = 0;
        HostVtxCache_Take(vHits, vMiss, vBytes, vEvict);
        const uint64_t vN = vHits + vMiss;
        if (vN)
            LOG_INFO("perf: host_vtx_cache hits {} misses {} hitPct {:.1f} bytes {} evict {}",
                     vHits, vMiss, 100.0 * (double)vHits / (double)vN, vBytes, vEvict);
    }
    {
        static int frameProf = -1;
        if (frameProf < 0)
        {
            const char* e = std::getenv("SCR_FRAME_PROFILE");
            frameProf = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (frameProf)
        {
            uint64_t flushNs = 0, xfNs = 0, prepNs = 0, flushN = 0, dixN = 0, decodeNs = 0;
            Render_FrameProfGet(&flushNs, &xfNs, &prepNs, &flushN, &dixN, true, &decodeNs);
            RenderSubmitProf sub{};
            Render_SubmitProfGet(&sub);
            Render_SubmitProfReset();
            const double xfb = xfbN ? (double)xfbN : 1.0;
            uint64_t srcXf = 0, srcBp = 0;
            uint32_t topReg[3]{}, topN[3]{};
            Render_FlushSrcStats(srcXf, srcBp, topReg, topN, true);
            if (srcXf || srcBp)
                LOG_INFO("perf: flush_src xf {} bp {} bpReg {:02x}:{} {:02x}:{} {:02x}:{}",
                         srcXf, srcBp, topReg[0], topN[0], topReg[1], topN[1], topReg[2], topN[2]);
            uint64_t s16v = 0, slowv = 0, k0[3]{}, k1[3]{}, kv[3]{};
            uint32_t kwhy[3]{};
            if (GfxNative_DecodeProfEnabled())
            {
                const GfxNativeStats& st = GfxNative_Stats();
                static uint64_t prevCat[8]{};
                const int nCat = (int)GfxDecodeCat::Count;
                uint64_t dcat[8]{};
                for (int i = 0; i < nCat && i < 8; i++)
                {
                    dcat[i] = st.catNs[i] - prevCat[i];
                    prevCat[i] = st.catNs[i];
                }
                LOG_INFO("perf: gx_cat cp {:.2f} xfImm {:.2f} xfIdx {:.2f} bp {:.2f} dl {:.2f} draw {:.2f} disp {:.2f} ms",
                         dcat[0] / 1e6, dcat[1] / 1e6, dcat[2] / 1e6, dcat[3] / 1e6, dcat[4] / 1e6, dcat[5] / 1e6,
                         dcat[6] / 1e6);
            }
            VertexLoader_SlowLayoutTake(s16v, slowv, k0, k1, kwhy, kv);
            if (s16v || slowv)
                LOG_INFO("perf: vtx_path s16 {} slow {} top {:08x}:{:016x}/{:016x}/{} "
                         "{:08x}:{:016x}/{:016x}/{} {:08x}:{:016x}/{:016x}/{}",
                         s16v, slowv, kwhy[0], k0[0], k1[0], kv[0], kwhy[1], k0[1], k1[1], kv[1], kwhy[2],
                         k0[2], k1[2], kv[2]);
            {
                extern void Render_TexHashTake(uint64_t& bytes, uint64_t& n, uint64_t& ns);
                uint64_t thB = 0, thN = 0, thNs = 0;
                Render_TexHashTake(thB, thN, thNs);
                LOG_INFO("perf: tex_hash {:.2f} ms/xfb {:.2f} MB/xfb {:.0f} textures/xfb",
                         thNs / 1e6 / xfb, thB / 1048576.0 / xfb, thN / xfb);
            }
            LOG_INFO("perf: frame_flush {:.2f} ms/xfb (prep {:.2f} xf {:.2f}) decode {:.2f} flushes {:.0f} dix {:.0f} "
                     "map {:.2f} ms x{} xfUp {} bind {}/{} cb {}/{} tex {}",
                     (flushNs * nsToMs) / xfb, (prepNs * nsToMs) / xfb, (xfNs * nsToMs) / xfb,
                     (decodeNs * nsToMs) / xfb,
                     flushN / xfb, dixN / xfb, (sub.mapNs * nsToMs) / xfb, sub.mapN,
                     sub.xfUploadN, sub.bindCalls, sub.bindSkipped, sub.cbUploadN, sub.cbSkipN,
                     sub.texLookupN);
        }
    }
    {
        extern void ShaderCache_OverlayLine(char* buf, size_t bufSize);
        char sc[192];
        ShaderCache_OverlayLine(sc, sizeof(sc));
        if (sc[0])
            LOG_INFO("perf: {}", sc);
    }
}
