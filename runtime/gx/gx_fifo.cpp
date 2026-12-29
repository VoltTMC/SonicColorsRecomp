// GX command processor: CP/PE registers, write-gather pipe and opcode decoding.
#include "gx_state.h"
#include "gx_shadow.h"
#include "gx_dl_replay.h"
#include "flush_track.h"
#include "host_vtx_cache.h"
#include "gfx_native.h"
#include "../debug/a2b_fifo_archive.h"
#include "../debug/a2c_scratch_replay.h"
#include "../debug/a3h_skeleton_palette.h"
#include "../debug/pose_interp.h"
#include "../debug/a3u_player_composite.h"
#include "../hw/hw.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"
#include "../platform/platform.h"
#include "../render/native_transform.h"
#include "../render/native_bp.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <signal.h>
#include <time.h>
#include <ucontext.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

GXState g_gx;

uint32_t PI_GetFifoWptr();
void PI_SetFifoWptr(uint32_t v);
uint32_t PI_GetFifoBase();
uint32_t PI_GetFifoEnd();

// ------------------------------------------------------------------ vertex layout
void GX_ComputeLayout(int vat, VertexLayout& l)
{
    GX_ComputeLayoutFromWords(g_gx.cp[CP_VCD_LO], g_gx.cp[CP_VCD_HI], g_gx.cp[CP_VAT_A + vat],
                              g_gx.cp[CP_VAT_B + vat], g_gx.cp[CP_VAT_C + vat], l);
}

// ------------------------------------------------------------------ PE registers
static uint16_t s_peRegs[0x40];
static uint16_t s_peToken = 0;
static bool s_peTokenInt = false, s_peFinishInt = false;
static uint16_t s_peIntCtrl = 0;   // bit0 token enable, bit1 finish enable
// PE flags are set by the GPU thread and acknowledged by the CPU thread
static std::recursive_mutex s_peMutex;

void GX_FifoPublishPending();
std::unique_lock<std::mutex> GX_SyncGPU();

static void PE_UpdateInterrupts()
{
    std::lock_guard lk(s_peMutex);
    PI_SetInterrupt(INT_CAUSE_PE_TOKEN, s_peTokenInt && (s_peIntCtrl & 1));
    PI_SetInterrupt(INT_CAUSE_PE_FINISH, s_peFinishInt && (s_peIntCtrl & 2));
}

uint16_t PE_Read16(uint32_t off)
{
    // A98: guest often polls PE finish/token after DrawDone lands in an incomplete
    // gather-pipe group. Publish (pad to 32) + sync so the GPU raises PE before
    // the CPU observes status — otherwise localW can sit a few bytes ahead of
    // ringW while the guest spins with gpuSleep=1 / typedPending=0.
    if (off == 0x0A || off == 0x0E)
    {
        GX_FifoPublishPending();
        (void)GX_SyncGPU();
    }
    switch (off)
    {
    case 0x0A:
        return (s_peIntCtrl & 3) | (s_peTokenInt ? 4 : 0) | (s_peFinishInt ? 8 : 0);
    case 0x0E:
        return s_peToken;
    default:
        if (off >= 0x10 && off < 0x30) return 0;   // perf counters
        return s_peRegs[(off / 2) & 0x3F];
    }
}

void PE_Write16(uint32_t off, uint16_t v)
{
    switch (off)
    {
    case 0x0A:
    {
        std::lock_guard lk(s_peMutex);
        s_peIntCtrl = v & 3;
        if (v & 4) s_peTokenInt = false;
        if (v & 8) s_peFinishInt = false;
        PE_UpdateInterrupts();
        break;
    }
    case 0x0E:
        s_peToken = v;
        break;
    default:
        s_peRegs[(off / 2) & 0x3F] = v;
        break;
    }
}

// ------------------------------------------------------------------ CP registers (memory-mapped)
static uint16_t s_cpRegs[0x40];
static uint32_t s_cpFifoBase, s_cpFifoEnd, s_cpHiWM, s_cpLoWM, s_cpRWDist, s_cpWptr, s_cpRptr, s_cpBreak;

uint16_t CP_Read16(uint32_t off)
{
    // status and FIFO pointers describe GPU progress: let it catch up first
    if (off == 0x00 || (off >= 0x30 && off <= 0x3A)) GX_SyncGPU();
    switch (off)
    {
    case 0x00:   // status: FIFO empty, GP idle for commands/reads
        return 0x0001 | 0x0004 | 0x0008 | 0x0010 | ((s_cpRegs[1] & 0) ? 0 : 0) | 0x000C;
    case 0x02: return s_cpRegs[1];
    case 0x20: return (uint16_t)s_cpFifoBase;
    case 0x22: return (uint16_t)(s_cpFifoBase >> 16);
    case 0x24: return (uint16_t)s_cpFifoEnd;
    case 0x26: return (uint16_t)(s_cpFifoEnd >> 16);
    case 0x28: return (uint16_t)s_cpHiWM;
    case 0x2A: return (uint16_t)(s_cpHiWM >> 16);
    case 0x2C: return (uint16_t)s_cpLoWM;
    case 0x2E: return (uint16_t)(s_cpLoWM >> 16);
    case 0x30: return 0;   // RW distance (we process synchronously)
    case 0x32: return 0;
    case 0x34: return (uint16_t)s_cpWptr;
    case 0x36: return (uint16_t)(s_cpWptr >> 16);
    case 0x38: return (uint16_t)s_cpWptr;   // read pointer == write pointer
    case 0x3A: return (uint16_t)(s_cpWptr >> 16);
    case 0x3C: return (uint16_t)s_cpBreak;
    case 0x3E: return (uint16_t)(s_cpBreak >> 16);
    default:
        return s_cpRegs[(off / 2) & 0x3F];
    }
}

void CP_Write16(uint32_t off, uint16_t v)
{
    auto lo = [&](uint32_t& r) { r = (r & 0xFFFF0000) | v; };
    auto hi = [&](uint32_t& r) { r = (r & 0xFFFF) | ((uint32_t)v << 16); };
    switch (off)
    {
    case 0x20: lo(s_cpFifoBase); g_wordPipe.recDirty = true; break;
    case 0x22: hi(s_cpFifoBase); g_wordPipe.recDirty = true; break;
    case 0x24: lo(s_cpFifoEnd); break;
    case 0x26: hi(s_cpFifoEnd); break;
    case 0x28: lo(s_cpHiWM); break;
    case 0x2A: hi(s_cpHiWM); break;
    case 0x2C: lo(s_cpLoWM); break;
    case 0x2E: hi(s_cpLoWM); break;
    case 0x30: lo(s_cpRWDist); break;
    case 0x32: hi(s_cpRWDist); break;
    case 0x34: lo(s_cpWptr); break;
    case 0x36: hi(s_cpWptr); break;
    case 0x38: lo(s_cpRptr); break;
    case 0x3A: hi(s_cpRptr); break;
    case 0x3C: lo(s_cpBreak); break;
    case 0x3E: hi(s_cpBreak); break;
    default:
        s_cpRegs[(off / 2) & 0x3F] = v;
        break;
    }
}

// ------------------------------------------------------------------ opcode decoder
static std::vector<uint8_t> s_fifo;    // pending bytes from the gather pipe
static size_t s_fifoPos = 0;

static inline uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t BE32(const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }

static void LoadCPReg(uint8_t reg, uint32_t v)
{
    g_gx.cp[reg] = v;
    Render_OnCP(reg);
}

static void LoadXF(uint32_t addr, uint32_t count, const uint8_t* data);
static void LoadIndexedXF(int array, uint32_t word);

void GX_FifoApplyCp(uint8_t reg, uint32_t v) { LoadCPReg(reg, v); }
void GX_FifoApplyXfImm(uint32_t addr, uint32_t count, const uint8_t* beData)
{
    LoadXF(addr, count, beData);
}
void GX_FifoApplyIndexedXf(int array, uint32_t word) { LoadIndexedXF(array, word); }

void Render_Flush();
void Render_NoteFlushSrc(int src, uint32_t bpReg);

// Only real float words. XF_MATERIAL0/1 (0x100c/0x100d) and the other channel
// colors are packed RGBA; white (0xFFFFFFFF) has a float exponent of 0xFF and
// was being discarded, which left lighting and bloom stuck.
static bool XfAddrHoldsFloat(uint32_t addr)
{
    if (addr < 0x0600) return true; // pos / normal / post matrices
    // Hardware lights: word 3 of each 16-word block is packed RGBA. The rest of
    // the block is attenuation, position and direction. A non-finite direction
    // becomes a full-white light in the vertex shader.
    if (addr < 0x0680)
        return ((addr - 0x0600) & 15u) >= 4u;
    if (addr >= 0x1000 + XF_VIEWPORT && addr < 0x1000 + XF_VIEWPORT + 6) return true;
    if (addr >= 0x1000 + XF_PROJECTION && addr < 0x1000 + XF_PROJECTION + 6) return true;
    return false;
}

static bool XfWordBad(uint32_t addr, uint32_t v)
{
    return XfAddrHoldsFloat(addr) && ((v >> 23) & 0xFFu) == 0xFFu;
}

static uint32_t XfKeepWord(uint32_t addr)
{
    if (addr < 0x1000) return NativeTransform::WordMem()[addr];
    if (addr < 0x1100) return NativeTransform::RegWordMem()[addr - 0x1000];
    return 0;
}

static void SanitizeXfWords(uint32_t addr, uint32_t count, uint32_t* words)
{
    for (uint32_t i = 0; i < count; i++)
    {
        if (!XfWordBad(addr + i, words[i])) continue;
        const uint32_t bad = words[i];
        const uint32_t kept = XfKeepWord(addr + i);
        words[i] = kept;
        static uint32_t logs = 0;
        if (logs++ < 16)
            LOG_WARN("gx: skipped NaN/Inf XF write at {:04x} word {:08x} kept {:08x}", addr + i, bad, kept);
    }
}

static void XfImmWriteHost(uint32_t addr, uint32_t count, const uint32_t* hostWords, bool forced)
{
    if (addr < 0x1000 && addr + count <= 0x1000)
    {
        if (forced) NativeTransform::WriteWordsForced(addr, count, hostWords);
        else NativeTransform::WriteWords(addr, count, hostWords);
        return;
    }
    if (addr >= 0x1000 && addr + count <= 0x1100)
    {
        if (forced) NativeTransform::WriteRegWordsForced(addr, count, hostWords);
        else NativeTransform::WriteRegWords(addr, count, hostWords);
        return;
    }
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t a = addr + i;
        if (a < 0x1000)
        {
            if (forced) NativeTransform::WriteWordsForced(a, 1, &hostWords[i]);
            else NativeTransform::WriteWords(a, 1, &hostWords[i]);
        }
        else if (a < 0x1100)
        {
            if (forced) NativeTransform::WriteRegWordsForced(a, 1, &hostWords[i]);
            else NativeTransform::WriteRegWords(a, 1, &hostWords[i]);
        }
    }
}

static bool XfImmPayloadIdentical(uint32_t addr, uint32_t count, const uint32_t* hostWords)
{
    if (addr < 0x1000 && addr + count <= 0x1000)
        return std::memcmp(NativeTransform::WordMem() + addr, hostWords, count * sizeof(uint32_t)) == 0;
    if (addr >= 0x1000 && addr + count <= 0x1100)
        return std::memcmp(NativeTransform::RegWordMem() + (addr - 0x1000), hostWords,
                           count * sizeof(uint32_t)) == 0;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t a = addr + i;
        if (a < 0x1000)
        {
            if (NativeTransform::WordMem()[a] != hostWords[i]) return false;
        }
        else if (a < 0x1100)
        {
            if (NativeTransform::RegWordMem()[a - 0x1000] != hostWords[i]) return false;
        }
    }
    return true;
}

void GX_ApplyXfImmHost(uint32_t addr, uint32_t count, const uint32_t* hostWords, bool fromTyped)
{
    // Typed XF loads carry up to 64 words (gfx_direct kXfWordsMax). The sanitized copy
    // must hold all of them: every later step reads `count` words from it.
    constexpr uint32_t kMaxWords = 64;
    if (!hostWords || count == 0 || count > kMaxWords) return;
    uint32_t sanitized[kMaxWords];
    bool anyBad = false;
    for (uint32_t i = 0; i < count; i++)
        if (XfWordBad(addr + i, hostWords[i])) anyBad = true;
    if (anyBad)
    {
        std::memcpy(sanitized, hostWords, count * sizeof(uint32_t));
        SanitizeXfWords(addr, count, sanitized);
        hostWords = sanitized;
    }

    const bool a108 = GfxNative_XfImmFifoBeFuseEnabled();
    const bool prof = GfxNative_ProfEnabled();
    const uint64_t freq = prof ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };

    // A107: early identical short-circuit — no Flush, no WriteWords walk, no OnXF.
    // Safe even with pending geometry: XF contents are unchanged, so sealed draws still
    // observe the same NativeTransform::FloatMem() they already depend on.
    uint64_t identNs = 0;
    if (GfxNative_XfImmIdenticalSkipEnabled())
    {
        const uint64_t tId = prof ? Platform_PerfCounter() : 0;
        const bool identical = XfImmPayloadIdentical(addr, count, hostWords);
        identNs = nsSince(tId);
        if (identical)
        {
            GfxNative_NoteXfImmFlush(true); // no flush entered
            GfxNative_NoteXfImmApply(true, true);
            GfxNative_NoteXfImmOrigin(/*fromFifo=*/!fromTyped, GX_InDisplayList(), /*fused=*/false,
                                      /*forcedWrite=*/false);
            if (prof) GfxNative_NoteXfImmStage(0, identNs, 0, count, 0);
            return;
        }
    }

    // A104 empty-flush skip on FIFO 0x10; A107 extends the same gate to typed Imm XF.
    const bool flushSkipOk =
        fromTyped ? GfxNative_XfImmIdenticalSkipEnabled() : GfxNative_XfImmFlushSkipEnabled();
    const bool pending = Render_HasPendingDraw();
    uint64_t flushNs = 0;
    if (pending || !flushSkipOk)
    {
        GfxNative_NoteXfImmFlush(false);
        if (pending) Render_NoteFlushSrc(0, 0);
        const uint64_t tFl = prof ? Platform_PerfCounter() : 0;
        Render_Flush();
        flushNs = nsSince(tFl);
    }
    else
        GfxNative_NoteXfImmFlush(true);

    // A108: non-identical path uses Forced write (identity already rejected above, or
    // A107 off → fall through to compare WriteWords for dirty accuracy).
    const bool forced = a108 && GfxNative_XfImmIdenticalSkipEnabled();
    const uint64_t tWr = prof ? Platform_PerfCounter() : 0;
    bool changed = true;
    if (forced)
        XfImmWriteHost(addr, count, hostWords, /*forced=*/true);
    else
    {
        if (addr < 0x1000 && addr + count <= 0x1000)
            changed = NativeTransform::WriteWords(addr, count, hostWords);
        else if (addr >= 0x1000 && addr + count <= 0x1100)
            changed = NativeTransform::WriteRegWords(addr, count, hostWords);
        else
        {
            changed = false;
            for (uint32_t i = 0; i < count; i++)
            {
                const uint32_t a = addr + i;
                if (a < 0x1000)
                    changed = NativeTransform::WriteWords(a, 1, &hostWords[i]) || changed;
                else if (a < 0x1100)
                    changed = NativeTransform::WriteRegWords(a, 1, &hostWords[i]) || changed;
            }
        }
    }
    const uint64_t writeNs = nsSince(tWr);

    // A107: skip Render_OnXF when payload is unchanged (A5i parity for Imm XF).
    const bool skipOnXf = GfxNative_XfImmIdenticalSkipEnabled() && !changed;
    if (!skipOnXf)
        Render_OnXF(addr, count, false);
    GfxNative_NoteXfImmApply(!changed, skipOnXf);
    GfxNative_NoteXfImmOrigin(/*fromFifo=*/!fromTyped, GX_InDisplayList(), /*fused=*/false, forced);
    if (prof) GfxNative_NoteXfImmStage(0, identNs, writeNs, count, flushNs);
}

static void LoadXF(uint32_t addr, uint32_t count, const uint8_t* data)
{
    if (count > 16) count = 16;
    const bool a108 = GfxNative_XfImmFifoBeFuseEnabled();
    const bool inDl = GX_InDisplayList();
    const bool prof = GfxNative_ProfEnabled();
    const uint64_t freq = prof ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };

    uint32_t hostWords[16];
    const uint64_t tBe = prof ? Platform_PerfCounter() : 0;
    if (a108)
    {
        // A108: FIFO payload at opcode+5 is typically misaligned — memcpy+bswap is defined
        // and beats byte-wise BE32 on the hot TR1 path (A5i indexed XF uses the same pattern
        // when guest rows are aligned; Imm XF FIFO cannot assume alignment).
        for (uint32_t i = 0; i < count; i++)
        {
            uint32_t be = 0;
            std::memcpy(&be, data + 4 * i, 4);
            hostWords[i] = __builtin_bswap32(be);
        }
    }
    else
    {
        for (uint32_t i = 0; i < count; i++)
            hostWords[i] = BE32(data + 4 * i);
    }
    const uint64_t beNs = nsSince(tBe);
    SanitizeXfWords(addr, count, hostWords);

    if (!a108)
    {
        GX_ApplyXfImmHost(addr, count, hostWords, /*fromTyped=*/false);
        // Origin noted inside ApplyXfImmHost; stage BE separately for FIFO.
        if (prof) GfxNative_NoteXfImmStage(beNs, 0, 0, 0, 0);
        return;
    }

    // A108 fused FIFO path: single identity probe → flush gate → Forced write (no 2nd compare).
    uint64_t identNs = 0;
    if (GfxNative_XfImmIdenticalSkipEnabled())
    {
        const uint64_t tId = prof ? Platform_PerfCounter() : 0;
        const bool identical = XfImmPayloadIdentical(addr, count, hostWords);
        identNs = nsSince(tId);
        if (identical)
        {
            GfxNative_NoteXfImmFlush(true);
            GfxNative_NoteXfImmApply(true, true);
            GfxNative_NoteXfImmOrigin(/*fromFifo=*/true, inDl, /*fused=*/true, /*forcedWrite=*/false);
            if (prof) GfxNative_NoteXfImmStage(beNs, identNs, 0, count, 0);
            return;
        }
    }

    const bool flushSkipOk = GfxNative_XfImmFlushSkipEnabled();
    const bool pending = Render_HasPendingDraw();
    uint64_t flushNs = 0;
    if (pending || !flushSkipOk)
    {
        GfxNative_NoteXfImmFlush(false);
        if (pending) Render_NoteFlushSrc(0, 0);
        const uint64_t tFl = prof ? Platform_PerfCounter() : 0;
        Render_Flush();
        flushNs = nsSince(tFl);
    }
    else
        GfxNative_NoteXfImmFlush(true);

    const uint64_t tWr = prof ? Platform_PerfCounter() : 0;
    if (GfxNative_XfImmIdenticalSkipEnabled())
        XfImmWriteHost(addr, count, hostWords, /*forced=*/true);
    else
    {
        // A107 off: retain compare WriteWords for dirty accuracy.
        if (addr < 0x1000 && addr + count <= 0x1000)
            NativeTransform::WriteWords(addr, count, hostWords);
        else if (addr >= 0x1000 && addr + count <= 0x1100)
            NativeTransform::WriteRegWords(addr, count, hostWords);
        else
            XfImmWriteHost(addr, count, hostWords, /*forced=*/false);
    }
    const uint64_t writeNs = nsSince(tWr);

    Render_OnXF(addr, count, false);
    GfxNative_NoteXfImmApply(/*identical=*/false, /*skippedOnXf=*/false);
    GfxNative_NoteXfImmOrigin(/*fromFifo=*/true, inDl, /*fused=*/true,
                              /*forcedWrite=*/GfxNative_XfImmIdenticalSkipEnabled());
    if (prof) GfxNative_NoteXfImmStage(beNs, identNs, writeNs, count, flushNs);
}

void GX_ExecuteIndexedXfResolved(const GfxNativeIndexedXfCmd& cmd)
{
    // A93: CP already resolved; do not re-read g_gx.cp. Guest mem still observed here.
    if (!cmd.cpResolved || cmd.array < 0 || cmd.array >= 16 || cmd.size == 0 || cmd.size > 16)
        return;
    const uint32_t base = cmd.arrayBase;
    const uint32_t stride = cmd.stride;
    const uint32_t index = cmd.index;
    const uint32_t size = cmd.size;
    const uint32_t addr = cmd.xfAddr & 0xFFF;
    const uint32_t guestEa = cmd.guestEa;
    const uint8_t* src = PhysPtr(guestEa);
    // Base, index and stride are guest data. A row that runs into the unmapped hole
    // between MEM1 and MEM2 (or past MEM2) would fault; load zeros instead.
    if (!HostBytesMapped(src, size * 4u))
    {
        static int warned = 0;
        if (warned++ < 8)
            LOG_WARN("GX: indexed XF row {:08x} ({} words) is outside guest RAM, loading zeros", guestEa, size);
        src = nullptr;
    }
    const bool prof = GfxNative_ProfEnabled();
    const bool applyOpt = GfxNative_IndexedXfApplyOptEnabled();
    const bool a179Ident = GfxNative_IdxXfIdentFlushSkipEnabled();
    const uint64_t freq = prof ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };

    if (A2b_FifoCaptureEnabled() && !Render_ReplayIsolationActive())
        A2b_OnIndexedXf(guestEa, size * 4);

    const uint64_t tApply0 = prof ? Platform_PerfCounter() : 0;

    // A3n: substitute interpolated ViewPos for the live player palette only.
    float interp[12];
    const bool useInterp = PoseInterp_Enabled() && size >= 12 &&
                           PoseInterp_OverrideIndexed(guestEa, index, stride, interp);

    uint32_t hostWords[16];
    uint64_t guestNs = 0;
    if (!useInterp && src)
    {
        // A86/A93: guest BE → host words (before Flush so A179 can identical-skip).
        const uint64_t tGuest0 = prof ? Platform_PerfCounter() : 0;
        const bool aligned = ((uintptr_t)src & 3u) == 0;
        if (aligned)
        {
            const uint32_t* s32 = reinterpret_cast<const uint32_t*>(src);
            for (uint32_t i = 0; i < size; i++)
                hostWords[i] = __builtin_bswap32(s32[i]);
        }
        else
        {
            for (uint32_t i = 0; i < size; i++)
                hostWords[i] = BE32(src + 4 * i);
        }
        guestNs = nsSince(tGuest0);
        SanitizeXfWords(addr, size, hostWords);
        // A179: A107 parity — identical payload ⇒ no Flush / WriteWords / OnXF even with
        // pending geometry (sealed draws already observe the same XF bytes).
        if (a179Ident && applyOpt && XfImmPayloadIdentical(addr, size, hostWords))
        {
            A3u_OnIndexedXf(guestEa, addr, size);
            A3h_OnIndexedXf(guestEa, base, index, stride, addr, size);
            GfxNative_NoteIndexedXfFlush(true);
            GfxNative_NoteIndexedXfApply(size * 4u, true, false, guestNs, 0, nsSince(tApply0), 0);
            GfxNative_NoteA179IdxXfIdentSkip();
            return;
        }
    }

    // A5h: empty Flush skip when INDEXED_XF_PLAYBACK=1 (same rule as A5f BP defer —
    // no pending geometry → Flush is a no-op).
    // A5j: time non-empty Flush separately — it was the bulk of inclusive xfIdx vs applyMs.
    uint64_t flushNs = 0;
    if (GfxNative_IndexedXfPlaybackOptEnabled() && !Render_HasPendingDraw())
        GfxNative_NoteIndexedXfFlush(true);
    else
    {
        const uint64_t tFlush = prof ? Platform_PerfCounter() : 0;
        if (Render_HasPendingDraw()) Render_NoteFlushSrc(0, 0);
        Render_SetFlushOriginIndexedXf(true);
        Render_Flush();
        Render_SetFlushOriginIndexedXf(false);
        flushNs = nsSince(tFlush);
        GfxNative_NoteIndexedXfFlush(false);
    }

    bool payloadChanged = true;
    if (useInterp)
    {
        const uint64_t tGuest0 = prof ? Platform_PerfCounter() : 0;
        for (uint32_t i = 0; i < 12; i++)
        {
            union
            {
                float f;
                uint32_t u;
            } c;
            c.f = interp[i];
            hostWords[i] = c.u;
        }
        for (uint32_t i = 12; i < size; i++)
            hostWords[i] = src ? BE32(src + 4 * i) : 0u;
        SanitizeXfWords(addr, size, hostWords);
        payloadChanged = NativeTransform::WriteWords(addr, size, hostWords);
        A3u_NotePlayerXfRow(addr, size);
        payloadChanged = true;
        guestNs = nsSince(tGuest0);
    }
    else
    {
        // hostWords already converted above when src != nullptr; write + mirror only here.
        const uint64_t tGuest1 = prof ? Platform_PerfCounter() : 0;
        if (!src)
        {
            for (uint32_t i = 0; i < size; i++)
                hostWords[i] = 0;
        }
        payloadChanged = NativeTransform::WriteWords(addr, size, hostWords);
        if (!applyOpt && !prof)
            payloadChanged = true; // pre-A5i: always treat as changed for OnXF
        A3u_OnIndexedXf(guestEa, addr, size);
        guestNs += nsSince(tGuest1);
    }

    // Skip MarkXfDirty / OnXF only when APPLY opt is on and payload is unchanged.
    const bool skipOnXf = applyOpt && !payloadChanged && !useInterp;
    bool calledOnXf = false;
    uint64_t onXfNs = 0;
    if (!skipOnXf)
    {
        const uint64_t tOn = prof ? Platform_PerfCounter() : 0;
        Render_OnXF(addr, size, true);
        onXfNs = nsSince(tOn);
        calledOnXf = true;
    }
    A3h_OnIndexedXf(guestEa, base, index, stride, addr, size);

    GfxNative_NoteIndexedXfApply(size * 4u, !payloadChanged && !useInterp, calledOnXf, guestNs, onXfNs,
                                 nsSince(tApply0), flushNs);
}

void GX_ApplyIndexedXf(int array, uint32_t index, uint32_t size, uint32_t addr)
{
    // A93 compat/oracle: still Resolve+Execute, but count as compatibility entry.
    GfxNativeIndexedXfCmd cmd{};
    cmd.op = GfxNative_IndexedXfOpOfArray(array);
    cmd.array = array;
    cmd.index = index;
    cmd.size = size;
    cmd.xfAddr = addr & 0xFFF;
    if (!GfxNative_ResolveIndexedXfCp(cmd))
        return;
    GfxNative_NoteIndexedXfCompatApply();
    GX_ExecuteIndexedXfResolved(cmd);
}

static void LoadIndexedXF(int array, uint32_t word)
{
    // A83/A85: same GfxNativeIndexedXfCmd the typed enqueue path produces.
    const uint8_t op = GfxNative_IndexedXfOpOfArray(array);
    const GfxNativeIndexedXfCmd cmd = GfxNative_MakeIndexedXfFromFifo(op, word);
    GfxNative_ApplyIndexedXfCmd(cmd);
}

static bool s_peSuppress = false;

void GX_SetPeSuppress(bool on) { s_peSuppress = on; }
bool GX_PeSuppressActive() { return s_peSuppress; }

void GX_PE_Finish()
{
    if (s_peSuppress) return;
    std::lock_guard lk(s_peMutex);
    s_peFinishInt = true;
    PE_UpdateInterrupts();
}

void GX_PE_Token(uint16_t token, bool interrupt)
{
    if (s_peSuppress) return;
    std::lock_guard lk(s_peMutex);
    s_peToken = token;
    if (interrupt)
    {
        s_peTokenInt = true;
        PE_UpdateInterrupts();
    }
}

static void LoadBP(uint32_t word)
{
    // A5c: shared apply with shadow validity / special classification.
    GX_ApplyBpWord(word);
}

static size_t RunCommands(const uint8_t* p, size_t n, bool inDisplayList, uint64_t maxCases = UINT64_MAX);

static uint32_t s_curDL = 0, s_curDLSize = 0;   // for diagnostics
static int s_dlDepth = 0;

bool GX_InDisplayList() { return s_dlDepth > 0; }

static void CallDisplayList(uint32_t addr, uint32_t size)
{
    s_curDL = addr;
    s_curDLSize = size;
    const uint8_t* p = PhysPtr(addr);
    // Address and size come straight from the command stream. A list that runs past
    // MEM1 / MEM2 (a game bug, a list rewritten mid-parse) would fault in the hash or
    // the parse; the GPU would read garbage there, so drawing nothing is the closest.
    if (!size) return;
    if (!HostBytesMapped(p, size))
    {
        static int n = 0;
        if (n++ < 16) LOG_WARN("GX: display list {:08x} size {:x} is outside guest RAM, skipped", addr, size);
        return;
    }
    if (A2b_FifoCaptureEnabled() && !Render_ReplayIsolationActive())
        A2b_OnDisplayList(addr, size);
    ++s_dlDepth;
    // A177: hash-keyed IR replay — hit skips opcode parse; miss compiles then RunCommands.
    if (!GxDl_TryReplay(addr, size))
    {
        const uint64_t t0 = (Perf_GxTimingOn() || GfxNative_ProfEnabled()) ? Platform_PerfCounter() : 0;
        RunCommands(p, size, true);
        if (t0)
        {
            const uint64_t freq = Platform_PerfFrequency();
            if (freq)
                GxDl_NoteRunNs((Platform_PerfCounter() - t0) * 1000000000ull / freq);
        }
    }
    --s_dlDepth;
}

// Returns number of bytes consumed (only complete commands are consumed).
// maxCases: stop after this many non-NOP switch cases (1 = single GP command / bulk idx run).
static size_t RunCommands(const uint8_t* p, size_t n, bool inDisplayList, uint64_t maxCases)
{
    size_t pos = 0;
    uint64_t cmds = 0;
    uint64_t cases = 0;
    const bool prof = GfxNative_ProfEnabled();
    const bool catProf = GfxNative_DecodeProfEnabled();
    const uint64_t t0 = prof ? Platform_PerfCounter() : 0;
    const uint64_t freq = (prof || catProf) ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };
    VertexLayout layout;
    auto finish = [&](size_t ret) -> size_t {
        if (prof && t0)
            GfxNative_NoteDecode(ret, cmds, nsSince(t0), !inDisplayList);
        return ret;
    };
    while (pos < n && cases < maxCases)
    {
        const uint8_t* c = p + pos;
        size_t left = n - pos;
        uint8_t op = c[0];
        size_t need;
        switch (op)
        {
        case 0x00:   // NOP — A5b: coalesce runs
        {
            size_t k = 1;
            while (k < left && c[k] == 0) k++;
            pos += k;
            continue;
        }
        case 0x08:
        {
            need = 6;
            if (left < need) return finish(pos);
            const uint64_t tc = catProf ? Platform_PerfCounter() : 0;
            LoadCPReg(c[1], BE32(c + 2));
            const uint64_t caseNs = nsSince(tc);
            if (catProf) GfxNative_NoteDecodeCat(GfxDecodeCat::Cp, caseNs);
            GfxNative_NoteOpcodeTiming(op, 1, caseNs, caseNs);
            cmds++;
            cases++;
            pos += need;
            continue;
        }
        case 0x10:
        {
            if (left < 5) return finish(pos);
            uint32_t w = BE32(c + 1);
            uint32_t count = ((w >> 16) & 0xF) + 1;
            need = 5 + 4 * (size_t)count;
            if (left < need) return finish(pos);
            const uint64_t tc = catProf ? Platform_PerfCounter() : 0;
            {
                GxStageRegion gxStage(kGxStageXf);
                LoadXF(w & 0xFFFF, count, c + 5);
            }
            const uint64_t caseNs = nsSince(tc);
            if (catProf) GfxNative_NoteDecodeCat(GfxDecodeCat::XfImm, caseNs);
            GfxNative_NoteOpcodeTiming(op, 1, caseNs, caseNs);
            cmds++;
            cases++;
            pos += need;
            continue;
        }
        case 0x20: case 0x28: case 0x30: case 0x38:
        {
            // A5h: consecutive consume when PLAYBACK=1.
            // A5j: DISPATCH=1 also consecutive + batched FIFO/opcode notes (atomics).
            const bool bulk =
                GfxNative_IndexedXfPlaybackOptEnabled() || GfxNative_IndexedXfDispatchOptEnabled();
            const bool dispatchOpt = GfxNative_IndexedXfDispatchOptEnabled();
            const uint64_t tc = catProf ? Platform_PerfCounter() : 0;
            const uint64_t tDisp0 = (prof && dispatchOpt) ? Platform_PerfCounter() : 0;
            uint64_t applyNsBefore = 0, flushNsBefore = 0;
            if (prof && dispatchOpt)
            {
                const GfxNativeStats& st = GfxNative_Stats();
                applyNsBefore = st.idxXfApplyNs;
                flushNsBefore = st.idxXfFlushNs;
            }
            size_t run = 0;
            uint64_t b20 = 0, b28 = 0, b30 = 0, b38 = 0;
            GxStageRegion gxStageIdx(kGxStageXf);   // the whole indexed-XF run
            do
            {
                if (left - run < 5) break;
                const uint8_t rop = c[run];
                if (rop != 0x20 && rop != 0x28 && rop != 0x30 && rop != 0x38) break;
                LoadIndexedXF(12 + ((rop >> 3) & 3), BE32(c + run + 1));
                if (dispatchOpt)
                {
                    if (rop == 0x20) b20++;
                    else if (rop == 0x28) b28++;
                    else if (rop == 0x30) b30++;
                    else b38++;
                }
                else
                {
                    GfxNative_NoteIndexedXfFifo(rop, inDisplayList);
                    GfxNative_NoteOpcode(rop);
                }
                cmds++;
                run += 5;
            } while (bulk && run < left);
            if (run == 0)
            {
                // Incomplete first command — wait for more bytes.
                return finish(pos);
            }
            if (dispatchOpt)
            {
                const uint64_t noteT0 = freq ? Platform_PerfCounter() : 0;   // nsSince(0) is 0
                GfxNative_NoteIndexedXfFifoBatch(b20, b28, b30, b38, inDisplayList, run / 5);
                const uint64_t noteNs = nsSince(noteT0);
                // Exclusive dispatch ≈ case wall − Apply − Flush − batch notes.
                const GfxNativeStats& st = GfxNative_Stats();
                const uint64_t workDelta = (st.idxXfApplyNs - applyNsBefore) + (st.idxXfFlushNs - flushNsBefore);
                const uint64_t caseNs = nsSince(tDisp0 ? tDisp0 : tc);
                const uint64_t excl =
                    caseNs > workDelta + noteNs ? caseNs - workDelta - noteNs : 0;
                GfxNative_NoteIndexedXfDispatch(excl, run / 5, noteNs);
                GfxNative_NoteOpcodeTimingMix(b20, b28, b30, b38, caseNs, excl);
            }
            else
                GfxNative_NoteOpcodeTiming(op, 1, nsSince(tc), nsSince(tc));
            if (catProf) GfxNative_NoteDecodeCat(GfxDecodeCat::XfIdx, nsSince(tc));
            cases++;
            pos += run;
            continue;
        }
        case 0x40:
        {
            need = 9;
            if (left < need) return finish(pos);
            if (inDisplayList)
                LOG_WARN("GX: nested display list call ignored");
            else
            {
                const uint64_t tc = catProf ? Platform_PerfCounter() : 0;
                CallDisplayList(BE32(c + 1) & 0x1FFFFFE0, BE32(c + 5));
                const uint64_t caseNs = nsSince(tc);
                if (catProf) GfxNative_NoteDecodeCat(GfxDecodeCat::DlCall, caseNs);
                GfxNative_NoteOpcodeTiming(op, 1, caseNs, caseNs);
            }
            if (inDisplayList) GfxNative_NoteOpcode(op);
            cmds++;
            cases++;
            pos += need;
            continue;
        }
        case 0x44:   // unknown metrics
            cases++;
            pos += 1;
            continue;
        case 0x48:   // invalidate vertex cache
            HostVtxCache_Clear();
            cases++;
            pos += 1;
            continue;
        case 0x61:
        {
            const bool bulk = GfxNative_BpDispatchOptEnabled();
            const uint64_t tc = catProf ? Platform_PerfCounter() : 0;
            const uint64_t tDisp0 = prof ? Platform_PerfCounter() : 0;
            const uint64_t bpHandlerBefore = prof ? GfxNative_Stats().bpHandlerNs : 0;
            size_t run = 0;
            GxStageRegion gxStageBp(kGxStageBp);   // the whole BP run; nested Flushes excluded
            // A173: bulk path uses one HasPendingDraw probe + at most one Flush for the
            // consecutive 0x61 run (LoadBP/ApplyBpWord still per-word Commit/OnBP).
            if (bulk && GfxNative_BpBurstApplyEnabled())
                run = GX_ApplyBpBurst(c, left);
            else
            {
                do
                {
                    if (left - run < 5) break;
                    if (c[run] != 0x61) break;
                    LoadBP(BE32(c + run + 1));
                    run += 5;
                } while (bulk && run < left);
            }
            if (run == 0) return finish(pos);
            const uint64_t caseNs = nsSince(tDisp0 ? tDisp0 : tc);
            const uint64_t workDelta = prof ? (GfxNative_Stats().bpHandlerNs - bpHandlerBefore) : 0;
            const uint64_t excl = caseNs > workDelta ? caseNs - workDelta : 0;
            if (prof) GfxNative_NoteBpDispatch(excl, run / 5);
            if (catProf) GfxNative_NoteDecodeCat(GfxDecodeCat::Bp, nsSince(tc));
            GfxNative_NoteOpcodeTiming(op, run / 5, caseNs, excl);
            cmds += run / 5;
            cases++;
            pos += run;
            continue;
        }
        default:
            if (op & 0x80)
            {
                if (left < 3) return finish(pos);
                int vat = op & 7;
                int prim = (op >> 3) & 7;
                uint32_t count = BE16(c + 1);
                {
                    // layouts only change with VCD/VAT writes; cache per VAT slot
                    struct Cached { uint32_t lo, hi, a, b, c; bool valid; VertexLayout l; };
                    static Cached cache[8];
                    Cached& ce = cache[vat];
                    uint32_t lo = g_gx.cp[CP_VCD_LO], hi = g_gx.cp[CP_VCD_HI];
                    uint32_t va = g_gx.cp[CP_VAT_A + vat], vb = g_gx.cp[CP_VAT_B + vat], vc = g_gx.cp[CP_VAT_C + vat];
                    if (!ce.valid || ce.lo != lo || ce.hi != hi || ce.a != va || ce.b != vb || ce.c != vc)
                    {
                        GX_ComputeLayout(vat, ce.l);
                        ce = { lo, hi, va, vb, vc, true, ce.l };
                    }
                    layout = ce.l;
                }
                need = 3 + (size_t)count * layout.size;
                if (count && layout.size == 0)
                {
                    static int warned = 0;
                    if (warned++ < 5)
                        LOG_WARN("GX: draw op {:02x} count {} with empty vertex layout (VCD {:08x}/{:08x} VAT{} {:08x} {:08x} {:08x}) in {}", op, count,
                                 g_gx.cp[CP_VCD_LO], g_gx.cp[CP_VCD_HI], vat, g_gx.cp[CP_VAT_A + vat], g_gx.cp[CP_VAT_B + vat], g_gx.cp[CP_VAT_C + vat],
                                 inDisplayList ? "DL" : "FIFO");
                }
                if (left < need) return finish(pos);
                if (count)
                {
                    if (!Render_ReplayIsolationActive() && A2b_FifoCaptureEnabled())
                    {
                        if (A2c_ClosureCaptureEnabled())
                            A2c_OnDraw(vat, count, c + 3, (uint32_t)(need - 3));
                        A2b_NoteDraw();
                    }
                    const uint64_t tc = catProf ? Platform_PerfCounter() : 0;
                    Render_Draw(prim, vat, count, c + 3, layout);
                    const uint64_t caseNs = nsSince(tc);
                    if (catProf) GfxNative_NoteDecodeCat(GfxDecodeCat::Draw, caseNs);
                    GfxNative_NoteOpcodeTiming(op, 1, caseNs, 0);
                }
                else
                    GfxNative_NoteOpcodeTiming(op, 1, 0, 0);
                cmds++;
                cases++;
                pos += need;
                continue;
            }
            {
                static int logged = 0;
                if (logged < 20)
                {
                    logged++;
                    std::string bytes;
                    for (size_t i = 0; i < std::min<size_t>(n, 24); i++) bytes += std::format("{:02x} ", p[i]);
                    LOG_ERROR("GX: unknown opcode {:02x} (in {} {:08x}/{} at +{}), dropping {} bytes; start: {}", op, inDisplayList ? "DL" : "FIFO",
                              inDisplayList ? s_curDL : 0, inDisplayList ? s_curDLSize : 0, pos, left, bytes);
                }
                else if (logged == 20)
                {
                    logged++;
                    LOG_ERROR("GX: further unknown-opcode errors suppressed");
                }
            }
            return finish(n);
        }
    }
    return finish(pos);
}

// Absolute FIFO-byte decode cursor in s_localW space (A84). Typed afterFifoW compares
// against this — not the ring publish watermark — so CP array updates decode before
// direct indexed XF that depends on them.
static size_t s_fifoDecodedW = 0;

static void CompactFifo()
{
    if (s_fifoPos > 1 << 20 || s_fifoPos == s_fifo.size())
    {
        s_fifo.erase(s_fifo.begin(), s_fifo.begin() + (std::ptrdiff_t)s_fifoPos);
        s_fifoPos = 0;
    }
}

// A84: interleave FIFO decode with typed-cmd drain so afterFifoW means "decoded".
static void ProcessFifoAndTyped()
{
    for (;;)
    {
        {
            GxStageRegion gxStage(kGxStageTyped);
            GfxNative_DrainReady(s_fifoDecodedW);
        }

        const size_t avail = s_fifo.size() - s_fifoPos;
        if (avail == 0) break;

        size_t nextWm = 0;
        size_t limit = avail;
        if (GfxNative_PeekTypedAfterFifoW(nextWm) && nextWm > s_fifoDecodedW)
        {
            const size_t until = nextWm - s_fifoDecodedW;
            if (until < limit) limit = until;
        }
        if (limit == 0)
        {
            // Watermark at decoded cursor — DrainReady above should have applied.
            // Avoid spinning if a typed cmd somehow disagrees.
            break;
        }

        // A141: `limit` already stops at the next typed-cmd watermark, so one
        // RunCommands covers every complete opcode before that watermark.
        // maxCases=1 (pre-A141) re-entered RunCommands per opcode whenever any
        // typed BP/XF was queued — both guest and GX threads sat near 100% while
        // topDecode only saw the inner handler time. A command that straddles the
        // watermark still falls through to the single-case fallback below.
        size_t used = RunCommands(s_fifo.data() + s_fifoPos, limit, false, UINT64_MAX);
        if (used == 0)
        {
            // Incomplete command in the limited window — finish that one command past wm.
            if (limit < avail)
            {
                used = RunCommands(s_fifo.data() + s_fifoPos, avail, false, 1ull);
                if (used == 0) break;
            }
            else
                break;
        }
        s_fifoPos += used;
        s_fifoDecodedW += used;
    }
    {
        GxStageRegion gxStage(kGxStageTyped);
        GfxNative_DrainReady(s_fifoDecodedW);
    }
    CompactFifo();
}

static void ProcessFifo()
{
    // Legacy entry: keep decode+drain ordering for callers that expect FIFO-only.
    ProcessFifoAndTyped();
}

static inline void AdvanceWptr(uint32_t bytes)
{
    // Keep PI write pointer moving through the CPU FIFO so the SDK sees progress.
    uint32_t w = PI_GetFifoWptr() + bytes;
    uint32_t end = PI_GetFifoEnd();
    if (end && w >= end) w = PI_GetFifoBase() + (w - end);
    PI_SetFifoWptr(w);
}

// ------------------------------------------------------------------ GPU thread
// Like Dolphin's dual-core mode: the CPU thread only appends write-gather bytes to
// a lock-free ring; a separate thread parses them and renders. The CPU waits for
// the GPU only when it reads GPU state (CP status, EFB peeks) or the ring is full.
// PE draw-done/token interrupts are raised from the GPU thread as on hardware.
bool g_gpuThread = true;
static constexpr size_t RING_SIZE = 32u << 20;
GxWordPipe g_wordPipe;
std::atomic<size_t> g_wordRingW{ 0 };        // published to the GPU
std::atomic<size_t> g_wordRingR{ 0 };        // consumed by the GPU
#define s_ring (g_wordPipe.ring)
#define s_localW (g_wordPipe.localW)
#define s_fifoCredit (g_wordPipe.credit)
#define s_gatherCount (g_wordPipe.gather)
#define s_threadStarted (g_wordPipe.live)
#define s_ringW g_wordRingW
#define s_ringR g_wordRingR
static std::atomic<bool> s_gpuSleeping{ false };
// The GX thread's sleep check and the producers' wake check form a store-then-load
// pair on each side (Dekker). Each side needs a full fence between its store and its
// load, or both can read the other's old value and the GX thread sleeps on queued work.
// With an OS process barrier the GX thread pays for both sides right before it sleeps,
// and the producers, which publish every 32 bytes, need only a compiler barrier.
static bool s_asymBarrier = false;   // set before the GX thread starts, then read-only
static constexpr uint32_t kGpuIdleWaitMs = 20;
static std::atomic<int> s_cpuWaiting{ 0 };      // CPU blocked on s_cpuWake
static PlatformEvent* s_gpuWake;
static PlatformEvent* s_cpuWake;
static std::mutex s_gpuLock;                    // held while the GPU executes commands

static constexpr uint32_t kGxSlots = 2048;
static std::atomic<uint32_t> s_gxSampleN{ 0 };
static std::atomic<uintptr_t> s_gxSampleIp[kGxSlots];
static std::atomic<uint32_t> s_gxSampleCnt[kGxSlots];

#if !defined(_WIN32)
static void GxSampleSig(int, siginfo_t*, void* ucp)
{
    auto* uc = static_cast<ucontext_t*>(ucp);
    uintptr_t ip = (uintptr_t)uc->uc_mcontext.gregs[REG_RIP];
    uint32_t i = (uint32_t)(ip * 0x9E3779B1u) & (kGxSlots - 1);
    for (int n = 0; n < 16; n++)
    {
        uintptr_t cur = s_gxSampleIp[i].load(std::memory_order_relaxed);
        if (cur == 0)
        {
            if (s_gxSampleIp[i].compare_exchange_strong(cur, ip, std::memory_order_relaxed))
                cur = ip;
        }
        if (cur == ip)
        {
            s_gxSampleCnt[i].fetch_add(1, std::memory_order_relaxed);
            s_gxSampleN.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        i = (i + 1) & (kGxSlots - 1);
    }
}

static void StartGxSampler()
{
    static int once = 0;
    if (once) return;
    once = 1;
    const char* e = std::getenv("SCR_A142_SAMPLE");
    if (!e || !e[0] || e[0] == '0') return;
    struct sigaction sa{};
    sa.sa_sigaction = GxSampleSig;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGUSR1, &sa, nullptr);
    struct sigevent sev{};
    sev.sigev_notify = SIGEV_THREAD_ID;
    sev.sigev_signo = SIGUSR1;
    sev._sigev_un._tid = (pid_t)syscall(SYS_gettid);
    timer_t timer{};
    if (timer_create(CLOCK_THREAD_CPUTIME_ID, &sev, &timer) != 0) return;
    struct itimerspec its{};
    its.it_interval.tv_nsec = 2000000;
    its.it_value.tv_nsec = 2000000;
    timer_settime(timer, 0, &its, nullptr);
}
#else
static void StartGxSampler() {}
#endif

void GxCpuSample_Dump(uint32_t draws)
{
    const uint32_t hits = s_gxSampleN.exchange(0);
    if (!hits) return;
    struct Row { uintptr_t ip; uint32_t n; };
    Row top[24]{};
    for (uint32_t i = 0; i < kGxSlots; i++)
    {
        const uint32_t n = s_gxSampleCnt[i].exchange(0);
        const uintptr_t ip = s_gxSampleIp[i].exchange(0);
        if (!n || !ip) continue;
        for (int t = 0; t < 24; t++)
        {
            if (n > top[t].n)
            {
                for (int j = 23; j > t; j--) top[j] = top[j - 1];
                top[t] = { ip, n };
                break;
            }
        }
    }
    std::ofstream out("/tmp/gx_samples.txt", std::ios::app);
    if (!out) return;
    out << "window draws " << draws << " hits " << hits << "\n";
    for (const auto& r : top)
        if (r.n) out << std::hex << r.ip << std::dec << " " << r.n << "\n";
}

static void GpuThread()
{
    Thread_SetName("GX");
    StartGxSampler();
    { void Crash_SetGxThread(); Crash_SetGxThread(); }
    GxStage_MarkGxThread();
    for (;;)
    {
        size_t r = s_ringR.load(std::memory_order_relaxed);
        size_t w = s_ringW.load(std::memory_order_acquire);
        if (w == r)
        {
            g_probeGxBusy.store(0, std::memory_order_relaxed);
            // A99: typed Imm/idx cmds can be ready after the ring has caught up
            // (SkipPipeBytes does not advance localW/ringW). Drain them before sleep;
            // otherwise WakeGpu alone leaves the GPU looping on an empty ring forever
            // while typedPending>0 and the guest waits for PE/CP effects.
            if (GfxNative_TypedReady(s_fifoDecodedW))
            {
                g_probeGxBusy.store(1, std::memory_order_relaxed);
                std::lock_guard lk(s_gpuLock);
                GxStage_BusyBegin();
                ProcessFifoAndTyped();
                GxStage_BusyEnd();
                if (s_cpuWaiting.load()) s_cpuWake->Set();
                continue;
            }
            if (s_cpuWaiting.load()) s_cpuWake->Set();
            // brief spin before sleeping: commands usually arrive in quick bursts
            for (int i = 0; i < 2000 && s_ringW.load(std::memory_order_acquire) == r &&
                            !GfxNative_TypedReady(s_fifoDecodedW);
                 i++)
                YieldProcessor();
            if (s_ringW.load(std::memory_order_acquire) == r && !GfxNative_TypedReady(s_fifoDecodedW))
            {
                s_gpuSleeping.store(true);
                // Recheck after publishing sleep flag so Publish/WakeGpu cannot race past us.
                // The barrier makes every producer store made before it visible to the
                // recheck; a producer that stores later sees the sleep flag and wakes us.
                if (!s_asymBarrier || !Platform_ProcessMemoryBarrier())
                    std::atomic_thread_fence(std::memory_order_seq_cst);
                // Every producer wakes us (Publish, typed enqueue, ring full, SyncGPU), and
                // with the barrier above no wake is lost, so the timeout is only a safety
                // net. At 2 ms an idle GX thread woke, spun and slept 500 times a second.
                if (s_ringW.load(std::memory_order_acquire) == r && !GfxNative_TypedReady(s_fifoDecodedW))
                    s_gpuWake->Wait(kGpuIdleWaitMs);
                s_gpuSleeping.store(false);
            }
            continue;
        }
        g_probeGxBusy.store(1, std::memory_order_relaxed);
        std::lock_guard lk(s_gpuLock);
        GxStage_BusyBegin();   // the ring copy below is stage-A work too
        size_t n = w - r;
        size_t off = r % RING_SIZE;
        size_t first = std::min(n, RING_SIZE - off);
        const size_t before = s_fifo.size();
        s_fifo.insert(s_fifo.end(), s_ring + off, s_ring + off + first);
        if (first < n) s_fifo.insert(s_fifo.end(), s_ring, s_ring + (n - first));
        if (A2b_FifoCaptureEnabled() && n > 0 && !Render_ReplayIsolationActive())
            A2b_OnFifoSubmission(s_fifo.data() + before, n);
        s_ringR.store(w, std::memory_order_release);
        // A84: decode FIFO interleaved with typed drain (afterFifoW = decoded bytes).
        // Pre-A84 drained against the ring publish watermark *before* ProcessFifo, so
        // direct indexed XF could read stale CP_ARRAY_BASE/STRIDE from the same batch.
        ProcessFifoAndTyped();
        GxStage_BusyEnd();
        if (s_cpuWaiting.load()) s_cpuWake->Set();
    }
}

void GX_ReplayCommands(const uint8_t* data, size_t n)
{
    if (!data || n == 0) return;
    RunCommands(data, n, false);
}

// A141: wake only if the GX thread has published that it is about to sleep.
// PlatformEvent::Set locks a mutex; calling it on every 32-byte gather and every
// typed BP/XF enqueue pegged both threads. The caller has just stored ringW or a
// typed command; the GX thread stores its sleep flag, then re-checks those. Acquire
// and release alone let each load pass the store before it (x86 store buffer), so
// both could miss and the GX thread slept up to 2 ms on queued work. With a fence
// between store and load on both sides (here a compiler barrier against the GX
// thread's process barrier, see s_asymBarrier):
//   - producer observes sleeping → Set (cannot miss the wait)
//   - producer observes running → the GX thread's recheck sees this publish
static inline void WakeGpuIfSleeping()
{
    if (!s_threadStarted) return;
    if (s_asymBarrier) std::atomic_signal_fence(std::memory_order_seq_cst);
    else std::atomic_thread_fence(std::memory_order_seq_cst);
    if (s_gpuSleeping.load(std::memory_order_relaxed))
        s_gpuWake->Set();
}

static inline void Publish()
{
    s_ringW.store(s_localW, std::memory_order_release);
    WakeGpuIfSleeping();
}

void GxWordPipe_Commit()
{
    if (g_wordPipe.gather)
    {
        AdvanceWptr(g_wordPipe.gather & ~31u);
        g_wordPipe.gather &= 31u;
    }
    Publish();
}

// Blocks until the GPU thread has executed everything written so far. The returned
// lock keeps it idle, so the caller may touch renderer state (EFB peeks).
static std::atomic<uint64_t> s_syncWaitNs{ 0 };

std::unique_lock<std::mutex> GX_SyncGPU()
{
    if (!s_threadStarted) return std::unique_lock<std::mutex>(s_gpuLock);
    extern void Perf_OnGxSyncBegin();
    extern void Perf_OnGxSyncEnd();
    // Pad incomplete gather then publish — bare Publish left localW-ringW gaps that
    // PE pollers only closed after A98; SyncGPU must close them too.
    GX_FifoPublishPending();
    // A173: CP status/pointer polls often SyncGPU when the ring is already drained.
    // Skip the wait loop (and Perf) when localW == ringR and typed queue is empty.
    if (GfxNative_BpBurstApplyEnabled())
    {
        const size_t target = s_localW;
        if (s_ringR.load(std::memory_order_acquire) == target && GfxNative_TypedPending() == 0)
        {
            GfxNative_NoteA173SyncGpuHit();
            return std::unique_lock<std::mutex>(s_gpuLock);
        }
    }
    Perf_OnGxSyncBegin();
    const uint8_t prevBlocked = g_probeGuestBlocked.exchange(2, std::memory_order_relaxed);
    s_cpuWaiting++;
    const uint64_t tSync = Platform_PerfCounter();
    for (;;)
    {
        const size_t target = s_localW;
        while (s_ringR.load(std::memory_order_acquire) != target)
        {
            s_gpuWake->Set();
            s_cpuWake->Wait(1);
        }
        // A99: ring catch-up is not full GPU sync. SkipPipeBytes-backed typed cmds
        // can remain ready with ringW==ringR; wait until the typed queue is empty.
        if (GfxNative_TypedPending() == 0) break;
        s_gpuWake->Set();
        s_cpuWake->Wait(1);
    }
    s_cpuWaiting--;
    g_probeGuestBlocked.store(prevBlocked, std::memory_order_relaxed);
    Perf_OnGxSyncEnd();
    GfxNative_NoteA173SyncGpuMiss();
    const uint64_t freq = Platform_PerfFrequency();
    if (freq)
        s_syncWaitNs.fetch_add((Platform_PerfCounter() - tSync) * 1000000000ull / freq, std::memory_order_relaxed);
    return std::unique_lock<std::mutex>(s_gpuLock);
}

std::unique_lock<std::mutex> GX_TryLockGPU()
{
    return std::unique_lock<std::mutex>(s_gpuLock, std::try_to_lock);
}

uint64_t GX_TakeSyncWaitNs()
{
    return s_syncWaitNs.exchange(0, std::memory_order_relaxed);
}

// s_gatherCount and s_fifoCredit are the word-pipe fields, shared with the inline store.

// Display list recording: GXBeginDisplayList points the CPU FIFO (PI registers) at a
// RAM buffer while the GP keeps reading its own FIFO (CP registers). Gather-pipe data
// then belongs in RAM, not in the command stream.
static inline bool RecordingToRAM()
{
    // PI base changes only when the game retargets the FIFO. The steady path is
    // the GPU ring, and this used to call into the PI block on every gather write.
    static uint32_t seenGen = 0;
    static uint32_t seenCp = 0xFFFFFFFFu;
    static bool rec = false;
    const uint32_t gen = g_piFifoGen.load(std::memory_order_relaxed);
    if (gen == seenGen && s_cpFifoBase == seenCp) return rec;
    seenGen = gen;
    seenCp = s_cpFifoBase;
    const uint32_t piBase = PI_GetFifoBase();
    rec = piBase && s_cpFifoBase && piBase != (s_cpFifoBase & 0x1FFFFFE0);
    g_wordPipe.recording = rec;
    g_wordPipe.recDirty = false;
    return rec;
}

static inline void Gather(const uint8_t* b, int n)
{
    // The fast word path cached free ring space. Any other write invalidates it.
    s_fifoCredit = 0;
    // Our gather bytes are forwarded immediately, so a FIFO switch starts with an
    // empty pipe: reset the 32-byte burst offset whenever the destination changes.
    static uint32_t lastDest = 0;
    bool rec = RecordingToRAM();
    uint32_t dest = rec ? PI_GetFifoBase() : 0;
    if (dest != lastDest)
    {
        lastDest = dest;
        s_gatherCount = 0;
        if (rec) LOG_DEBUG("GX: recording display list at {:08x}", dest);
    }
    if (rec)
    {
        uint32_t w = PI_GetFifoWptr() + s_gatherCount;
        for (int i = 0; i < n; i++) *PhysPtr(w + i) = b[i];
        FlushTrack_MarkHostWrite(w, (uint32_t)n);   // gather pipe writes RAM directly
        s_gatherCount += n;
        if (s_gatherCount >= 32)
        {
            AdvanceWptr(s_gatherCount & ~31u);
            s_gatherCount &= 31;
        }
        return;
    }
    const uint64_t tg0 = GfxNative_ProfEnabled() ? Platform_PerfCounter() : 0;
    if (s_threadStarted)
    {
        while (s_localW + n - s_ringR.load(std::memory_order_acquire) > RING_SIZE)
        {
            Publish();
            s_gpuWake->Set();
            s_cpuWaiting++;
            const uint8_t prevBlocked = g_probeGuestBlocked.exchange(2, std::memory_order_relaxed);
            s_cpuWake->Wait(1);
            g_probeGuestBlocked.store(prevBlocked, std::memory_order_relaxed);
            s_cpuWaiting--;
        }
        size_t off = s_localW % RING_SIZE;
        if (off + n <= RING_SIZE) memcpy(s_ring + off, b, n);
        else for (int i = 0; i < n; i++) s_ring[(s_localW + i) % RING_SIZE] = b[i];
        s_localW += n;
    }
    else
    {
        s_fifo.insert(s_fifo.end(), b, b + n);
        if (A2b_FifoCaptureEnabled() && !Render_ReplayIsolationActive())
            A2b_OnFifoSubmission(b, (size_t)n);
    }
    if (GfxNative_ProfEnabled() && tg0)
    {
        const uint64_t freq = Platform_PerfFrequency();
        const uint64_t ns = freq ? (Platform_PerfCounter() - tg0) * 1000000000ull / freq : 0;
        GfxNative_NoteGather((uint64_t)n, ns);
    }
    s_gatherCount += n;
    if (s_gatherCount >= 32)
    {
        AdvanceWptr(s_gatherCount & ~31u);
        s_gatherCount &= 31;
        if (s_threadStarted) Publish();
        else
        {
            ProcessFifo();
        }
    }
}

void GPFifo_Write8(uint8_t v) { Gather(&v, 1); }
void GPFifo_Write16(uint16_t v) { uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)v }; Gather(b, 2); }
void GPFifo_Write32(uint32_t v)
{
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    Gather(b, 4);
}

// Called when the game explicitly flushes (e.g. GXFlush pads with 32 bytes); also useful before
// presenting.
void GX_FlushPipe()
{
    GX_FifoPublishPending();
}

// Starts the GPU thread (after the renderer is initialised).
void GX_StartThread()
{
    if (!g_gpuThread || s_threadStarted) return;
    s_ring = (uint8_t*)Platform_AllocPages(RING_SIZE);
    s_gpuWake = new PlatformEvent();
    s_cpuWake = new PlatformEvent();
    // One barrier now both registers it (Linux) and tells whether the system has it.
    s_asymBarrier = Platform_ProcessMemoryBarrier();
    s_threadStarted = true;
    std::thread(GpuThread).detach();
    LOG_INFO("GX: running on a separate thread");
}

void GX_Init()
{
    memset(&g_gx, 0, sizeof(g_gx));
    g_gx.bpMaskValue = 0xFFFFFF;
    NativeBP::Reset();
    NativeBP::ResetStats();
    NativeTransform::ResetRegs();
    std::memset(NativeTransform::Live().mem, 0, sizeof(NativeTransform::Live().mem));
    NativeTransform::ResetStats();
    LOG_INFO("A94: NativeTransform owns XF regs (0x1000–0x10FF); g_gx.xfregs is mirror");
    LOG_INFO("A97: NativeBP owns BP regs + material/pipeline semantics; g_gx.bp is mirror");
    GxShadow_InvalidateAll("GX_Init");
    s_fifo.reserve(1 << 20);
}

// ---- A5a hooks for typed direct XF (gfx_direct.cpp) ----
size_t GX_FifoBytesWritten() { return s_localW; }

GXFifoLiveness GX_FifoLiveness()
{
    GXFifoLiveness L{};
    L.localW = s_localW;
    L.ringW = s_ringW.load(std::memory_order_acquire);
    L.ringR = s_ringR.load(std::memory_order_acquire);
    L.decodedW = s_fifoDecodedW;
    L.gatherCount = s_gatherCount;
    L.cpuWaiting = s_cpuWaiting.load(std::memory_order_relaxed);
    L.gpuSleeping = s_gpuSleeping.load(std::memory_order_relaxed) ? 1 : 0;
    {
        std::lock_guard lk(s_peMutex);
        L.peFinishInt = s_peFinishInt ? 1 : 0;
        L.peTokenInt = s_peTokenInt ? 1 : 0;
        L.peIntCtrl = s_peIntCtrl;
    }
    return L;
}
void GX_FifoPublishPending()
{
    if (s_gatherCount)
    {
        // Pad out the current 32-byte gather group as GXFlush would, then publish.
        static const uint8_t kPad[32]{};
        const int need = (32 - (int)(s_gatherCount & 31)) & 31;
        if (need) Gather(kPad, need);
    }
    if (s_threadStarted) Publish();
    else
        ProcessFifo();
}
void GX_FifoSkipPipeBytes(uint32_t bytes)
{
    // Match write-gather accounting for bytes never written to the ring (A5a direct).
    s_gatherCount += bytes;
    if (s_gatherCount >= 32)
    {
        AdvanceWptr(s_gatherCount & ~31u);
        s_gatherCount &= 31;
        if (s_threadStarted) Publish();
    }
}
bool GX_FifoRecordingToRAM() { return RecordingToRAM(); }
void GX_FifoWakeGpu()
{
    // A141: coalesce. A99's unconditional Set raced less often but locked the
    // event mutex on every typed enqueue. Acquire-load of s_gpuSleeping plus the
    // GX thread's recheck-after-store keeps the wakeup (see WakeGpuIfSleeping).
    if (s_threadStarted) WakeGpuIfSleeping();
    else ProcessFifo();
}
