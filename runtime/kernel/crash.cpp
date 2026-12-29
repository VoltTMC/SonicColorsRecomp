// Crash reporting: maps host faults back to guest functions and dumps guest state. The
// fault handler, host stack walks and the sampling profilers are in platform/*/crash.cpp.
#include "crash.h"
#include "threads.h"
#include "memory.h"
#include "../env.h"
#include "../log.h"
#include "../cpu/cpu.h"
#include "../platform/platform.h"
#include "../perf.h"
#include "../gx/video.h"
#include "../gx/gx_state.h"
#include "../gx/gfx_native.h"
#include "../render/native_bp.h"
#include "../render/native_transform.h"
#include "../debug/decoupled_present.h"
#include "../debug/a80_frame_health.h"
#include "../debug/a100_frame_progress.h"
#include "../region.h"
#include "../game_addrs.h"

#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

static std::vector<std::pair<uintptr_t, uint32_t>> s_hostToGuest;

void Crash_BuildMap()
{
    for (const PPCFuncMapping* m = Region_Code().funcs; m->host; m++)
        s_hostToGuest.push_back({ (uintptr_t)m->host, m->guest });
    // Overridden functions keep the recompiled body at a different address from the
    // trampoline in the table above. Without this, samples inside the body are
    // credited to whichever function was linked just before it.
    if (g_ppcOriginals && g_gameAddrs)
    {
        const uint32_t n = Region_Code().addrCount;
        for (uint32_t i = 0; i < n; i++)
        {
            if (!g_ppcOriginals[i]) continue;
            s_hostToGuest.push_back({ (uintptr_t)g_ppcOriginals[i], g_gameAddrs[i] });
        }
    }
    std::sort(s_hostToGuest.begin(), s_hostToGuest.end());
    // An overridden entry in the function table is an 8-byte trampoline. Anything
    // past it is not that guest function. A full body that sorts last keeps a
    // wide tail so its own bytes are not reported as guest 0.
    if (!s_hostToGuest.empty())
    {
        const uintptr_t last = s_hostToGuest.back().first;
        const uint32_t guest = s_hostToGuest.back().second;
        bool trampoline = false;
        if (g_ppcOriginals && g_gameAddrs)
        {
            const uint32_t n = Region_Code().addrCount;
            for (uint32_t i = 0; i < n && !trampoline; i++)
            {
                if (g_gameAddrs[i] != guest || !g_ppcOriginals[i]) continue;
                trampoline = (uintptr_t)g_ppcOriginals[i] != last;
            }
        }
        const uintptr_t end = trampoline ? last + 8 : last + 0x1000000;
        s_hostToGuest.push_back({ end, 0 });
    }
}

uint32_t Crash_GuestFunctionForHost(uintptr_t rip)
{
    auto it = std::upper_bound(s_hostToGuest.begin(), s_hostToGuest.end(), std::make_pair(rip, 0xFFFFFFFFu));
    if (it == s_hostToGuest.begin()) return 0;
    --it;
    return it->second;
}

uintptr_t Crash_FirstHostFunction() { return s_hostToGuest.empty() ? 0 : s_hostToGuest[0].first; }

void Crash_DumpContext(const PPCContext& c)
{
    for (int i = 0; i < 32; i += 4)
        LOG_ERROR("  r{:<2}={:08x} r{:<2}={:08x} r{:<2}={:08x} r{:<2}={:08x}", i, c.r[i], i + 1, c.r[i + 1], i + 2, c.r[i + 2], i + 3, c.r[i + 3]);
    LOG_ERROR("  lr={:08x} ctr={:08x} msr={:08x}", c.lr, c.ctr, c.msr);
}

// ---------------------------------------------------------------- watchdog
// The watchdog reads guest stacks and thread lists while the game runs, so the values it
// follows can be stale or garbage. Only follow ones in MEM1/MEM2: a read in the unmapped
// hole between them faults and the crash handler would end a game that was only stalled.
static bool GuestWordOk(uint32_t a, uint32_t size = 4)
{
    if (a & 3) return false;
    const bool mem1 = a >= 0x80000000u && a - 0x80000000u <= MEM1_SIZE - size;
    const bool mem2 = a >= 0x90000000u && a - 0x90000000u <= MEM2_SIZE - size;
    return mem1 || mem2;
}

extern uint32_t g_framesPresented;
extern "C" uint32_t g_cfgFrameRate;

static void WatchdogThread()
{
    extern std::atomic<bool> g_pauseRequested;
    uint32_t lastFrames = 0;
    bool pausedBefore = false;
    for (;;)
    {
        Platform_SleepMs(3000);
        if (!Crash_GuestThreadKnown()) continue;
        // Paused (focus loss): the guest thread is parked on purpose and presents nothing.
        // Reporting that as a stall logged ~40 lines every 3 s for as long as the game sat
        // in the background, and sampling interrupted the parked thread. Skip the interval
        // it was paused in, and the one it resumed in (it may not have presented yet).
        const bool paused = g_pauseRequested.load(std::memory_order_relaxed);
        if (paused || pausedBefore)
        {
            pausedBefore = paused;
            lastFrames = g_framesPresented;
            continue;
        }
        // sample a few times and report the most frequent guest functions
        uint32_t samples[16];
        uintptr_t hostPc[16]{};
        for (int i = 0; i < 16; i++)
        {
            hostPc[i] = Crash_SampleGuestPC();
            samples[i] = Crash_GuestFunctionForHost(hostPc[i]);
            Platform_SleepMs(5);
        }
        std::string s;
        for (int i = 0; i < 16; i++) s += std::format("{:08X} ", samples[i]);
        extern uint32_t g_excCount[16];
        extern uint32_t PI_Read32(uint32_t off);
        extern uint32_t g_viFieldCount;
        {
            extern int g_audioPeak;
            static uint32_t lastFields = 0;
            static uint64_t lastQpc = 0;
            uint64_t q = Platform_PerfCounter();
            double secs = lastQpc ? (double)(q - lastQpc) / Platform_PerfFrequency() : 3.0;
            lastQpc = q;
            extern int g_audioUnderruns, g_audioDrops, g_audioRepeats, g_audioQueueMinMs;
            extern uint64_t g_audioFrames;
            static uint64_t lastAudio = 0;
            static uint64_t lastSim = 0, lastXfb = 0, lastUniquePres = 0, lastPresent = 0;
            const char* tgt = g_cfgFrameRate == 0 ? (Perf_UnlockedVariableDt() ? "unlocked" : "uncapped-legacy")
                              : (g_cfgFrameRate >= 60 || Perf_Guest60Forced() ? "60/guest" : "30");
            const uint64_t sim = Perf_GuestFrameIndex();
            const uint64_t xfb = Perf_XfbFrameIndex();
            const uint64_t uniquePres = Perf_UniqueFramesPresentedIndex();
            const uint64_t present = Perf_PresentFrameIndex();
            const float dispHz = Video_DisplayRefreshHz();
            // present_calls = swapchain Present() (may re-show the same XFB).
            // unique_xfb = guest EFB→XFB copies. unique_frames_presented = first Present per XFB.
            // display_refresh_hz = physical monitor mode — not equal to present_calls.
            static uint64_t lastMid = 0, lastPoseOk = 0, lastGx = 0;
            const uint64_t midPres = Render_UniqueMidPresentTotal();
            DecoupledPresentStats dp{};
            if (DecoupledPresent_Enabled())
                DecoupledPresent_GetStats(dp);
            extern uint64_t Render_TakeFlushNs();
            const uint64_t gxWaitNs = GX_TakeSyncWaitNs();
            const uint64_t flushNs = Render_TakeFlushNs();
            const double simSteps = (double)(sim - lastSim);
            const double gxMs = simSteps > 0.0 ? ((double)gxWaitNs / 1e6) / simSteps : 0.0;
            const double flushMs = simSteps > 0.0 ? ((double)flushNs / 1e6) / simSteps : 0.0;
            const std::string flushStr = Perf_GxTimingOn() ? std::format("{:.2f} ms", flushMs) : std::string("off");
            uint64_t gapNs = 0, waitNs = 0, gapCpuNs = 0;
            Perf_TakeLiveFrameNs(gapNs, waitNs, gapCpuNs);
            const double gapMs = simSteps > 0.0 ? ((double)gapNs / 1e6) / simSteps : 0.0;
            const double gapCpuMs = simSteps > 0.0 ? ((double)gapCpuNs / 1e6) / simSteps : 0.0;
            const double waitMs = simSteps > 0.0 ? ((double)waitNs / 1e6) / simSteps : 0.0;
            double spikeWorstMs = 0.0;
            uint64_t spikeLongN = 0, spikeHitchN = 0;
            Perf_TakeFrameSpikes(spikeWorstMs, spikeLongN, spikeHitchN);
            uint32_t guestMode = samples[0];
            uintptr_t hostMode = hostPc[0];
            int guestModeN = 0;
            for (int i = 0; i < 16; i++)
            {
                int c = 0;
                for (int j = 0; j < 16; j++)
                    if (samples[j] == samples[i]) c++;
                if (c > guestModeN)
                {
                    guestModeN = c;
                    guestMode = samples[i];
                    hostMode = hostPc[i];
                }
            }
            LOG_INFO("status: target {} | simulation_hz {:.1f} | unique_xfb {:.1f} | "
                     "unique_frames_presented {:.1f} | present_calls {:.1f} | "
                     "unique_mid {:.1f} | mid_poseOk {:.1f} | mid_gx {:.1f} | mid_ms {:.2f} | "
                     "guest_vi_hz {:.2f} | display_refresh_hz {:.0f} | vsync {}{} | "
                     "present {:.2f} ms | GPU blit {:.2f} ms | gx {:.2f} ms | flush {} | "
                     "gap {:.2f}/{:.2f} ms | worst {:.1f} ms long {} hitch {} | wait {:.2f} ms | guest {:08X}x{} host {:x} | draws/xfb {} | RSS {} MiB | "
                     "audio peak {} underruns {} drops {} repeats {} rate {:.0f} Hz qmin {} ms",
                     tgt,
                     (sim - lastSim) / secs,
                     (xfb - lastXfb) / secs,
                     (uniquePres - lastUniquePres) / secs,
                     (present - lastPresent) / secs,
                     (midPres - lastMid) / secs,
                     (dp.uniqueMidPoseOk - lastPoseOk) / secs,
                     (dp.uniqueMidPoseGx - lastGx) / secs,
                     dp.lastMidMs,
                     (g_viFieldCount - lastFields) / secs,
                     dispHz,
                     g_videoConfig.vsync ? "on" : "off",
                     Video_AllowTearing() ? "+tear" : "",
                     Perf_PresentMsSmooth(), Perf_GpuMsSmooth(), gxMs, flushStr, gapMs, gapCpuMs, spikeWorstMs, spikeLongN, spikeHitchN, waitMs,
                     guestMode, guestModeN, (unsigned long long)hostMode, Perf_LastXfbDraws(),
                     Platform_ProcessRssMb(),
                     g_audioPeak, g_audioUnderruns, g_audioDrops, g_audioRepeats,
                     (g_audioFrames - lastAudio) / secs, g_audioQueueMinMs);
            lastMid = midPres;
            lastPoseOk = dp.uniqueMidPoseOk;
            lastGx = dp.uniqueMidPoseGx;
            extern void Perf_LogStatus(double);
            Perf_LogStatus(secs);
            g_audioRepeats = 0;
            lastAudio = g_audioFrames;
            g_audioUnderruns = g_audioDrops = 0;
            g_audioQueueMinMs = -1;
            lastFields = g_viFieldCount;
            lastSim = sim;
            lastXfb = xfb;
            lastUniquePres = uniquePres;
            lastPresent = present;
            g_audioPeak = 0;
        }
        if (g_framesPresented == lastFrames)
        {
            A80_OnWatchdogStall(g_framesPresented);
            A100_DumpStall(g_framesPresented);
            LOG_INFO("watchdog: no new frames; guest at: {}", s);
            {
                // A98: report wait dependencies without advancing queues or skipping work.
                const GXFifoLiveness fl = GX_FifoLiveness();
                const NativeBP::Stats& bp = NativeBP::GetStats();
                const NativeTransform::Stats& xf = NativeTransform::GetStats();
                LOG_INFO("A100-liveness: xfb={} fifoW={} ringW={} ringR={} decodedW={} "
                         "gather={} cpuWait={} gpuSleep={} typedPending={} "
                         "peFin={} peTok={} peCtrl={:x} "
                         "bpWrites={} bpGen={} xfRegW={} xfMemW={}",
                         g_framesPresented, fl.localW, fl.ringW, fl.ringR, fl.decodedW,
                         fl.gatherCount, fl.cpuWaiting, fl.gpuSleeping, GfxNative_TypedPending(),
                         fl.peFinishInt, fl.peTokenInt, fl.peIntCtrl,
                         bp.writes, bp.generation, xf.regWrites, xf.writes);
            }
            LOG_INFO("  exceptions: ext={} dec={}  PI cause={:08x} mask={:08x}  VI fields={}  curThread={:08x}", g_excCount[4], g_excCount[8],
                     PI_Read32(0), PI_Read32(4), g_viFieldCount, Read32(0x800000E4));
            extern uint16_t VI_Read16(uint32_t off);
            LOG_INFO("  VI: DI0={:04x}{:04x} DI1={:04x}{:04x} DI2={:04x}{:04x} DI3={:04x}{:04x} vtr={:04x} dcr={:04x} beam={}", VI_Read16(0x30), VI_Read16(0x32),
                     VI_Read16(0x34), VI_Read16(0x36), VI_Read16(0x38), VI_Read16(0x3A), VI_Read16(0x3C), VI_Read16(0x3E), VI_Read16(0), VI_Read16(2), VI_Read16(0x2C));
            bool armed; extern uint64_t Dec_Deadline(bool*); uint64_t dl = Dec_Deadline(&armed);
            LOG_INFO("  DEC armed={} remaining={}", armed, (int64_t)(dl - Timebase_Now()));
            if (g_curThread)
            {
                const PPCContext& c = g_curThread->ctx;
                std::string bt;
                uint32_t fp = c.r[1];
                for (int i = 0; i < 12 && GuestWordOk(fp); i++) { uint32_t nx = Read32(fp); if (!GuestWordOk(nx, 8)) break; bt += std::format("{:08x} ", Read32(nx + 4)); fp = nx; }
                LOG_INFO("  current fiber: lr={:08x} msr={:08x} r1={:08x} r3={:08x} chain: {}", c.lr, c.msr, c.r[1], c.r[3], bt);
            }
            extern void Crash_DumpThreads();
            Crash_DumpThreads();
        }
        else
            A80_OnWatchdogProgress(g_framesPresented);
        lastFrames = g_framesPresented;
    }
}

// BKR_IRQ_STALLS=1: sample where the guest thread is when it has not polled interrupts

void Crash_StartWatchdog()
{
    Crash_StartSamplers();
    std::thread(WatchdogThread).detach();
    // SCR_TEST_PAUSE=start,end (seconds) (legacy BKR_*): focus-loss pause without touching focus
    if (const char* tp = EnvGet("SCR_TEST_PAUSE", "BKR_TEST_PAUSE"))
    {
        int a = 0, b = 0;
        if (sscanf(tp, "%d,%d", &a, &b) == 2 && b > a)
            std::thread([a, b] {
                extern std::atomic<bool> g_pauseRequested;
                Platform_SleepMs(a * 1000);
                g_pauseRequested = true;
                Platform_SleepMs((b - a) * 1000);
                g_pauseRequested = false;
            }).detach();
    }
}

// Walk the OS active thread queue and print each thread with a back-chain trace.
void Crash_DumpThreads()
{
    uint32_t t = Read32(0x800000DC);
    for (int n = 0; t && n < 32; n++)
    {
        if (!GuestWordOk(t, 0x300)) break;   // last field read is at 0x2FC
        uint16_t state = Read16(t + 0x2C8);
        int32_t prio = (int32_t)Read32(t + 0x2D0);
        uint32_t queue = Read32(t + 0x2DC);
        uint32_t sp = Read32(t + 4);
        std::string bt;
        uint32_t fp = sp;
        for (int i = 0; i < 10 && GuestWordOk(fp); i++)
        {
            uint32_t next = Read32(fp);
            if (!GuestWordOk(next, 8)) break;
            bt += std::format("{:08x} ", Read32(next + 4));
            fp = next;
        }
        LOG_INFO("  thread {:08x} state={} prio={} queue={:08x} sp={:08x} lr-chain: {}", t, state, prio, queue, sp, bt);
        t = Read32(t + 0x2FC);
    }
}
