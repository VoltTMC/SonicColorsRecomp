#pragma once
#include <atomic>
#include <cstdint>

// Overlap probe (SCR_OVERLAP_PROBE=1 with --perf): a sampler thread reads these and
// reports how much of each frame the guest and the GX thread spend working at once.
// Guest: 0 running, 1 idle (every guest thread blocked), 2 blocked on the GX thread
// (GX_SyncGPU / ring full). GX: 1 while it has commands to process.
extern std::atomic<uint8_t> g_probeGuestBlocked;
extern std::atomic<uint8_t> g_probeGxBusy;

// Lightweight frame-pipeline diagnostics (--perf). Separates guest sim, VI, GX sync,
// host render/present so an in-stage 30 Hz cap can be attributed correctly.

void Perf_SetEnabled(bool on);
bool Perf_Enabled();
// GX-thread wall-clock timers: the status line's `flush` and the dl-mesh
// hash/replay/stamp/run ms. They read the clock for every draw and display list,
// which costs about a microsecond a read where the OS clock is HPET or the ACPI
// timer. On with --perf or SCR_GX_TIMING=1; otherwise the status line prints
// `flush off` and the dl-mesh ms stay 0.
extern bool g_perfGxTiming;
inline bool Perf_GxTimingOn() { return g_perfGxTiming; }
bool Perf_UncappedFrameWaitActive();   // true during FrameLoopWait when --frame-rate 0
// VI wait fields published each FrameLoopWait (0=uncapped, 1=guest-60, 2=native 30Hz).
extern "C" uint32_t Perf_WaitFields();
// Dt published to E19B0; same as WaitFields (1 when uncapped).
extern "C" uint32_t Perf_DtFields();
// True only when SCR_GUEST_60 / --guest-60 forces wait=1.
extern "C" bool Perf_Guest60Forced();
// Unlocked (frame_rate 0) with a variable timestep: one guest step per host frame,
// dt = measured frame time. False under SCR_UNLOCKED_LEGACY=1 (fixed 60 Hz sim with
// re-Presents) or the decoupled-present experiments.
bool Perf_UnlockedVariableDt();
// Game time in seconds: the sum of the dt every guest step was given. Use it for
// holds / cooldowns that must not depend on how many steps run per second.
double Perf_GuestSimSeconds();
float Perf_LastGuestDt();   // dt (seconds) the last guest step was given
// dt (seconds) of the guest step running now. Call it from inside a guest step (overrides
// of game functions); between steps it is the dt the next step will get.
float Perf_CurrentGuestDt();
void Renderer_RepeatLastXfb();

// Cutscene / pacing diagnostics (SCR_CUTSCENE_DIAG=1). Once a second: guest steps and
// their dt, VI fields, XFBs, time in the unlocked pacing wait and how much of it had a
// guest thread READY but not running, run time per guest thread, and .sfd bytes read.
// Each host frame longer than SCR_CUTSCENE_DIAG_HITCH_MS (default 25) is logged.
bool Perf_CutsceneDiag();
extern std::atomic<uint64_t> g_diagIdleTicks;   // Sched_IdleWait (perf-counter ticks)
extern std::atomic<uint64_t> g_diagPaceTicks;   // PaceUnlocked host waits (ticks)
void Perf_NoteDiscRead(const char* path, size_t bytes);   // disc reader threads

void Perf_OnGuestFrameBegin();
void Perf_OnGuestFrameEnd();
// Always-on split of one guest step: work between FrameLoopWait calls, and time
// inside the wait. Nanoseconds accumulated since the previous take.
void Perf_TakeLiveFrameNs(uint64_t& gapNs, uint64_t& waitNs, uint64_t& gapCpuNs);
// Monotonic counters (always incremented; independent of --perf).
uint64_t Perf_GuestFrameIndex();   // simulation steps (FrameLoopWait)
uint64_t Perf_XfbFrameIndex();     // unique guest XFB copies
uint64_t Perf_PresentFrameIndex(); // host Present() calls (includes re-presents)
// First Present of each new XFB (excludes Renderer_RepeatLastXfb).
uint64_t Perf_UniqueFramesPresentedIndex();
// Since the last call: longest interval between unique presented frames, intervals over
// twice the running average, and intervals over 25 ms.
void Perf_TakeFrameSpikes(double& worstMs, uint64_t& longN, uint64_t& hitchN);
// Uncapped only: cap re-present rate while sim stays at 60 Hz (0 = display refresh).
void Perf_SetHostFpsCap(int cap);
int Perf_HostFpsCap();
void Perf_OnViSpinSample(bool spinning);   // called from VIGetRetraceCount override
// FrameLoopWait post-EQ VI barriers (flush / next-retrace); skipped=true when uncapped bypasses.
void Perf_OnViPostWaitSample(bool skipped);
// A152: VIWaitNextRetrace / OSSleepThread enter/exit — LR histograms (gap vs in-wait).
void Perf_OnViWaitEnter(uint32_t lr);
void Perf_OnViWaitExit();
void Perf_OnOsSleepEnter(uint32_t lr);
void Perf_OnOsSleepExit();
// A153: OSResumeThread enter — LR histogram (gap vs in-wait) under SCR_A151_TRACE.
void Perf_OnOsResumeEnter(uint32_t lr);
// A155: OSWakeupThread enter (non-idle) — LR histogram under SCR_A151_TRACE.
void Perf_OnOsWakeEnter(uint32_t lr);
// A155: EventSet (fn_805393B8) enter — caller LR histogram under SCR_A151_TRACE.
void Perf_OnEventSetEnter(uint32_t lr);
void Perf_OnEventWaitEnter(uint32_t lr);
void Perf_OnGxSyncBegin();
void Perf_OnGxSyncEnd();
// A142: SCR_A142_GUEST_FIFO_PROF=1 — exclusive time in GPFifo_Write* and typed enqueue.
// No-op when the env is unset (one relaxed load).
void Perf_MarkGuestThread();
bool Perf_FifoProfEnabled();
void Perf_NoteFifoWrite(int nbytes, uint64_t ns);
void Perf_NoteTypedEnqueue(int isBp, uint64_t ns);
void Perf_OnPresentBegin();
void Perf_OnPresentEnd();
void Perf_OnXfbCopy();                     // guest requested XFB present
void Perf_OnViField();                     // host VI field (A151 trace; no-op unless SCR_A151_TRACE)
void Perf_NoteXfbDraws(uint32_t draws);    // 3D draw calls since previous XFB

// Last Present() wall time in ms (includes VSync wait). Always sampled.
float Perf_LastPresentMs();
float Perf_PresentMsSmooth();
uint32_t Perf_LastXfbDraws();
void Perf_NoteGpuNs(uint64_t gpuNs);   // from D3D11 timestamp queries (one frame late)
float Perf_GpuMsSmooth();              // 0 if no GPU timing yet
// A4a: split Present wall into blit/overlay prep vs swapchain Present().
void Perf_NotePresentSplit(uint64_t prepNs, uint64_t presentCallNs);

// Watchdog / status line: append rates when --perf is on.
void Perf_LogStatus(double secs);

// GX stage profile (SCR_GX_STAGE_PROFILE=1 with --perf). Splits GX-thread time into
// what a two-stage split would keep on the decode thread (stage A: FIFO decode, DL
// replay, vertex loading, key building, texture hashing/decoding) and what would move
// to a D3D11 submit thread (stage B: work on the immediate context). Only time on the
// GX thread counts. Regions nest: a parent region's time excludes its children, so
// a Flush inside an EFB copy is still split A/B. See docs/GX_TWO_STAGE_SPLIT_PLAN.md.
enum GxStageKind : int
{
    // Stage A (would stay on the decode thread). Time in RunCommands and the GX loop
    // outside every region below is reported as "rest" (opcode parse, CP loads, ring copy).
    kGxStageFlushA = 0,   // D3D11 Flush minus its context work: keys, shaders, textures, hashes
    kGxStageDlCheck,      // GxDl_TryReplay minus Replay: lookup, hash, stamp, rebuild bookkeeping
    kGxStageDlReplay,     // Replay of a display list's IR, minus the work it calls into
    kGxStageVtx,          // Render_Draw: vertex loading and batching, minus nested Flush
    kGxStageBp,           // BP register runs from the FIFO (LoadBP)
    kGxStageXf,           // XF loads, immediate and indexed
    kGxStageTyped,        // typed BP/XF commands queued by the guest (GfxNative_DrainReady)
    // Parts of kGxStageDlCheck (nested in it; dl-check's own time is what is left).
    kGxStageDlLookup,     // FindEntry
    kGxStageDlHash,       // the skip decision (flush lines) or the hash itself
    kGxStageDlPrep,       // array bases, head bytes, MeshOf, base and VAT stamps
    kGxStageDlStamp,      // vertex-source stamp, span bookkeeping, mesh quick check
    kGxStageDlPost,       // after a rebuild replay: commit, first-draw note
    // Stage B (would move to a D3D11 submit thread).
    kGxStageXfUp,         // XF bank Map/memcpy/Unmap
    kGxStageCbUp,         // constant buffer Map/memcpy/Unmap
    kGxStageGeomDraw,     // VB/IB Map/memcpy, binds, DrawIndexed
    kGxStageEfb,          // EFB copy / clear / XFB copy (context work)
    kGxStagePresent,      // Video_Present on the GX thread
    kGxStageCount,
    kGxStageFirstB = kGxStageXfUp
};
extern bool g_gxStageProf;   // set once at start, read-only after
inline thread_local bool t_gxStageThread = false;
uint64_t Platform_PerfCounter();
// Region clock: the TSC on x86-64 (a few ns a read; the profile has about ten reads
// per draw), the platform counter elsewhere. Converted to ms against the platform
// counter when logged.
#if defined(__x86_64__) || defined(_M_X64)
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
inline uint64_t GxStage_Now() { return __rdtsc(); }
#else
inline uint64_t GxStage_Now() { return Platform_PerfCounter(); }
#endif
void GxStage_Add(int kind, uint64_t ticks);
void GxStage_BusyBegin();               // GX thread starts processing commands
void GxStage_BusyEnd();
void GxStage_NoteDraw();                // one D3D11 DrawIndexed batch
void GxStage_NoteDlCall();              // one GxDl_TryReplay call
void GxStage_FrameEnd();                // GX thread, at each XFB copy
void GxStage_MarkGxThread();
inline thread_local uint64_t t_gxStageInner = 0;   // ticks of finished regions on this thread
struct GxStageRegion
{
    uint64_t t0 = 0, inner0 = 0;
    int kind;
    explicit GxStageRegion(int k) : kind(k)
    {
        if (g_gxStageProf && t_gxStageThread)
        {
            inner0 = t_gxStageInner;
            t0 = GxStage_Now();
        }
    }
    ~GxStageRegion()
    {
        if (!t0) return;
        const uint64_t el = GxStage_Now() - t0;
        const uint64_t inner = t_gxStageInner - inner0;
        GxStage_Add(kind, el > inner ? el - inner : 0);
        t_gxStageInner = inner0 + el;
    }
    GxStageRegion(const GxStageRegion&) = delete;
    GxStageRegion& operator=(const GxStageRegion&) = delete;
};
