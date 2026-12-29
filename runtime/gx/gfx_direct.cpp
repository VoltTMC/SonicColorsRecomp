// A5a–A5c: opt-in direct GX SDK → typed GX-thread commands (ordered vs FIFO).
#include "gfx_native.h"
#include "gx_defer.h"
#include "gx_dl_replay.h"
#include "gx_shadow.h"
#include "gx_state.h"
#include "../cpu/ppc_context.h"
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"
#include "../platform/platform.h"
#include "../render/native_transform.h"
#include "../render/native_bp.h"
#include "native_render.h"

#include <atomic>
#include <cstring>
#include <mutex>

size_t GX_FifoBytesWritten();
void GX_FifoPublishPending();
void GX_FifoSkipPipeBytes(uint32_t bytes);
bool GX_FifoRecordingToRAM();
void GX_FifoWakeGpu();

namespace
{
constexpr size_t kTypedCap = 1u << 14;
constexpr uint32_t kXfWordsMax = 64;

enum class TypedKind : uint8_t { Xf = 0, Bp, XfIdx };

struct TypedCmd
{
    TypedKind kind = TypedKind::Xf;
    size_t afterFifoW = 0;
    uint32_t addr = 0;   // XF dest (Imm/Idx) or BP word
    uint32_t count = 0;  // Imm word count / Idx size
    uint32_t words[kXfWordsMax]{}; // Imm payload; Idx: [0]=array [1]=index
};

std::atomic<uint32_t> s_typedW{ 0 };
std::atomic<uint32_t> s_typedR{ 0 };
TypedCmd s_typed[kTypedCap];

GfxNativeStats s_stats{};
std::mutex s_statsMu;

int s_direct = -1;
int s_directBp = -1;
int s_directHot = -1;
// A105 diagnostic / correctness: IND_IMASK flush-skip only when shadow matches guest word.
// Sub-path kill switches (default follow HOT): SCR_A5D_IMASK_FLUSH_SKIP, SCR_A5D_HOT_TXINVAL,
// SCR_A5D_HOT_SU — set any to 0 to disable that HOT sub-path while leaving others on.
int s_imaskFlushSkip = -1;
int s_hotTxInval = -1;
int s_hotSu = -1;
int s_directKsel = -1;
int s_directTexObj = -1;
int s_directIdxXf = -1;
int s_directIdxXfExt = -1;
int s_idxXfPlayback = -1;
int s_idxXfApply = -1;
int s_idxXfDispatch = -1;
int s_idxXfFlushOpt = -1;
int s_bpDispatch = -1;
int s_bpBurstApply = -1; // A173 SCR_A173_BP_BURST
int s_xfImmFlushSkip = -1;
int s_bpEmptyFlushSkip = -1; // A122 SCR_A122_BP_EMPTY_FLUSH_SKIP
int s_bpOnBpSkip = -1;       // A133 SCR_A133_BP_ONBP_SKIP
int s_tevIdentSkip = -1;     // A134 SCR_A134_TEV_IDENT_SKIP
int s_tevOnBpFast = -1;      // A137 SCR_A137_TEV_ONBP_FAST
int s_nestedCpuOpt = -1;     // A140 SCR_A140_NESTED_CPU_OPT
int s_nestedFlushOpt = -1;   // A160 SCR_A160_NESTED_FLUSH_OPT
int s_decodeOpt = -1;        // A161 SCR_A161_DECODE_OPT
int s_dlVtxCache = -1;       // A178 SCR_A178_DL_VTX_CACHE (default OFF — rejected)
int s_a179Ident = -1;        // A179 SCR_A179_IDENT_FAST
int s_a181Immediate = -1;    // A181 SCR_A181_IMMEDIATE_FLUSH
int s_a183PipeThin = -1;     // A183 SCR_A183_PIPE_THIN_REFRESH
int s_a187Immediate = -1;    // A187 SCR_A187_GX_IMMEDIATE
int s_a188BpGenSkip = -1;    // A188 (follows A187)
int s_a191Opt = -1;          // A191 nest BP/OnBP DX11-cheap
int s_a195Opt = -1;          // A195 DX11 leftover tax cut
int s_thinFlush = -1;        // A162 SCR_A162_THIN_FLUSH
int s_stickyVsSkip = -1;     // A165 SCR_A165_STICKY_VS_SKIP
int s_stickyPsSkip = -1;     // A166 SCR_A166_STICKY_PS_SKIP
int s_xfImmIdenticalSkip = -1;
int s_xfImmFifoBeFuse = -1;
int s_xfSealReuse = -1; // A109 SCR_A109_XF_SEAL_REUSE
int s_matSealReuse = -1; // A110 SCR_A110_MAT_SEAL_REUSE
int s_pipeSealReuse = -1; // A111 SCR_A111_PIPE_SEAL_REUSE
int s_matMissReuse = -1; // A112 SCR_A112_MAT_MISS_REUSE
int s_asmReuse = -1;     // A113 SCR_A113_ASM_REUSE
int s_matSlotFast = -1;  // A114 SCR_A114_MAT_SLOT_FAST
int s_sealOpt = -1;      // A115 SCR_A115_SEAL_OPT
int s_retainReuse = -1;  // A116 SCR_A116_RETAIN_REUSE
int s_packetCopyOpt = -1; // A117 SCR_A117_PACKET_COPY_OPT
int s_matSealOpt = -1;    // A118 SCR_A118_MATERIAL_SEAL_OPT
int s_vkExecOpt = -1;     // A119 SCR_A119_VK_EXEC_OPT (mirrors VkGx; logged here for parity)
int s_vkDescOpt = -1;     // A120 SCR_A120_VK_DESCRIPTOR_OPT
int s_vkTexOpt = -1;      // A121 SCR_A121_VK_TEXTURE_OPT
int s_prof = -1;
int s_decodeProf = -1;

uint64_t MonoNs()
{
    static uint64_t freq = 0;
    if (!freq) freq = Platform_PerfFrequency();
    if (!freq) return 0;
    return Platform_PerfCounter() * 1000000000ull / freq;
}

// Hot counter updates: relaxed atomics (GX-thread writers; LogStats may tear slightly).
static inline void AtomicAddU64(uint64_t& v, uint64_t n)
{
    __atomic_fetch_add(&v, n, __ATOMIC_RELAXED);
}

// Resolved once. After that EnsureFlags is called on every GX command from both
// the guest and the GX thread; walking the getenv chain was ~15% of heavy CPU. The
// ready check is inline: the out-of-line call (a large frame with a stack guard)
// was still about 5% of the GX thread's CPU in stg110.
std::atomic<int> s_flagsReady{ 0 };

[[gnu::noinline, gnu::cold]] void EnsureFlagsSlow()
{
    // A101: A5a–A5e SDK→typed adapters default ON (`!= '0'`), matching A5g–A5k.
    // Set env=0 to restore legacy FIFO encode/decode for that family.
    if (s_direct < 0)
    {
        const char* e = std::getenv("SCR_A5A_DIRECT");
        s_direct = (e && e[0] == '0') ? 0 : 1;
        if (s_direct)
            LOG_INFO("A5a/A101: DIRECT=1 (default) — Pos/Nrm/TexMtxImm → typed XF (SNCP8P 8036EE10/EE90/EF50)");
    }
    if (s_directBp < 0)
    {
        const char* e = std::getenv("SCR_A5C_DIRECT_BP");
        s_directBp = (e && e[0] == '0') ? 0 : 1;
        if (s_directBp)
            LOG_INFO("A5c/A101: DIRECT_BP=1 (default) — Blend/Z/TEV/PE → typed BP (SNCP8P D500–E080)");
    }
    if (s_directHot < 0)
    {
        const char* e = std::getenv("SCR_A5D_DIRECT_HOT");
        s_directHot = (e && e[0] == '0') ? 0 : 1;
        if (s_directHot)
            LOG_INFO("A5d/A101: DIRECT_HOT=1 (default) — IND_IMASK/SU_SCALE/TX_INVAL (SNCP8P D400/D430/C930/C9C0/CA40/A8B0)");
    }
    if (s_imaskFlushSkip < 0)
    {
        const char* e = std::getenv("SCR_A5D_IMASK_FLUSH_SKIP");
        // Default ON when HOT is on; =0 forces always-emit IND_IMASK (A105 probe/fix).
        s_imaskFlushSkip = (e && e[0] == '0') ? 0 : 1;
    }
    if (s_hotTxInval < 0)
    {
        const char* e = std::getenv("SCR_A5D_HOT_TXINVAL");
        s_hotTxInval = (e && e[0] == '0') ? 0 : 1;
    }
    if (s_hotSu < 0)
    {
        const char* e = std::getenv("SCR_A5D_HOT_SU");
        s_hotSu = (e && e[0] == '0') ? 0 : 1;
    }
    if (s_directKsel < 0)
    {
        const char* e = std::getenv("SCR_A5D_DIRECT_KSEL");
        s_directKsel = (e && e[0] == '0') ? 0 : 1;
        if (s_directKsel)
            LOG_INFO("A5d/A101: DIRECT_KSEL=1 (default) — GXSetTevSwapMode → KSEL 0xF6 (SNCP8P D2B0)");
    }
    if (s_directTexObj < 0)
    {
        const char* e = std::getenv("SCR_A5E_DIRECT_TEXOBJ");
        s_directTexObj = (e && e[0] == '0') ? 0 : 1;
        if (s_directTexObj)
            LOG_INFO("A5e/A101: DIRECT_TEXOBJ=1 (default) — GXLoadTexObj/PreLoaded/LoadTlut (SNCP8P C5C0/C730/C7C0)");
    }
    // A83: indexed-XF family defaults ON (`!= '0'`). FIFO/DL still used for recording
    // and for opcodes without SDK adapters (0x30/0x38). Set env=0 to restore legacy.
    if (s_directIdxXf < 0)
    {
        const char* e = std::getenv("SCR_A5G_DIRECT_INDEXED_XF");
        s_directIdxXf = (e && e[0] == '0') ? 0 : 1;
        if (s_directIdxXf)
            LOG_INFO("A5g/A83: DIRECT_INDEXED_XF=1 (default) — Pos/NrmMtxIndx → typed XF idx");
    }
    if (s_directIdxXfExt < 0)
    {
        // A85: typed Tex/Light idx banks default ON. No SNCP8P SDK writers for 0x30/0x38;
        // guest traffic is DL FIFO → MakeFromFifo → Apply. Host MakeTex/MakeLight + enqueue
        // share the same cmd. env=0 disables tex/light typed enqueue.
        const char* e = std::getenv("SCR_A5H_DIRECT_INDEXED_XF_EXT");
        s_directIdxXfExt = (e && e[0] == '0') ? 0 : 1;
        if (s_directIdxXfExt)
            LOG_INFO("A85/A5h: DIRECT_INDEXED_XF_EXT=1 (default) — Tex/Light typed idx (0x30/0x38)");
    }
    if (s_idxXfPlayback < 0)
    {
        const char* e = std::getenv("SCR_A5H_INDEXED_XF_PLAYBACK");
        s_idxXfPlayback = (e && e[0] == '0') ? 0 : 1;
        if (s_idxXfPlayback)
            LOG_INFO("A5h/A83: INDEXED_XF_PLAYBACK=1 (default) — skip empty Flush; consecutive idx decode");
    }
    if (s_idxXfApply < 0)
    {
        const char* e = std::getenv("SCR_A5I_INDEXED_XF_APPLY");
        s_idxXfApply = (e && e[0] == '0') ? 0 : 1;
        if (s_idxXfApply)
            LOG_INFO("A5i/A83: INDEXED_XF_APPLY=1 (default) — bulk BE convert + identical dirty skip");
    }
    if (s_idxXfDispatch < 0)
    {
        const char* e = std::getenv("SCR_A5J_INDEXED_XF_DISPATCH");
        s_idxXfDispatch = (e && e[0] == '0') ? 0 : 1;
        if (s_idxXfDispatch)
            LOG_INFO("A5j/A83: INDEXED_XF_DISPATCH=1 (default) — consecutive idx decode + batched notes");
    }
    if (s_idxXfFlushOpt < 0)
    {
        const char* e = std::getenv("SCR_A5K_INDEXED_XF_FLUSH_OPT");
        s_idxXfFlushOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_idxXfFlushOpt)
            LOG_INFO("A5k/A83: INDEXED_XF_FLUSH_OPT=1 (default) — Flush tex-decode skip on cache hit");
    }
    if (s_bpDispatch < 0)
    {
        // A170: default ON (was A104 diagnostic opt-in). Consecutive 0x61 runs share one
        // dispatch note; LoadBP still per-word. Opt out: SCR_A104_BP_DISPATCH=0.
        const char* e = std::getenv("SCR_A104_BP_DISPATCH");
        s_bpDispatch = (e && e[0] == '0') ? 0 : 1;
        if (s_bpDispatch)
            LOG_INFO("A170/A104: BP_DISPATCH=1 (default) — consecutive FIFO/DL BP ops bulk-dispatched "
                     "(set SCR_A104_BP_DISPATCH=0 for per-op dispatch)");
        else
            LOG_INFO("A104: BP_DISPATCH=0 — per-op BP dispatch");
    }
    if (s_bpBurstApply < 0)
    {
        const char* e = std::getenv("SCR_A173_BP_BURST");
        s_bpBurstApply = (e && e[0] == '0') ? 0 : 1;
        if (s_bpBurstApply)
            LOG_INFO("A173: BP_BURST=1 (default) — consecutive 0x61 Apply shares one pending-draw probe "
                     "+ SyncGPU drained early-out (set SCR_A173_BP_BURST=0 to disable)");
        else
            LOG_INFO("A173: BP_BURST=0 — per-word ApplyBpWord flush probe; SyncGPU always waits");
    }
    if (s_xfImmFlushSkip < 0)
    {
        const char* e = std::getenv("SCR_A104_XF_IMM_FLUSH_SKIP");
        s_xfImmFlushSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_xfImmFlushSkip)
            LOG_INFO("A104: XF_IMM_FLUSH_SKIP=1 (default) — ordinary FIFO 0x10 skips empty Render_Flush");
    }
    if (s_bpEmptyFlushSkip < 0)
    {
        const char* e = std::getenv("SCR_A122_BP_EMPTY_FLUSH_SKIP");
        s_bpEmptyFlushSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_bpEmptyFlushSkip)
            LOG_INFO("A122: BP_EMPTY_FLUSH_SKIP=1 (default) — GX_ApplyBpWord skips empty Render_Flush "
                     "(Commit/OnBP immediate; A5f OnBP defer unchanged)");
    }
    if (s_bpOnBpSkip < 0)
    {
        const char* e = std::getenv("SCR_A133_BP_ONBP_SKIP");
        s_bpOnBpSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_bpOnBpSkip)
            LOG_INFO("A133: BP_ONBP_SKIP=1 (default) — skip no-op Render_OnBP (EFB/TLUT/konst still immediate; "
                     "A5f unchanged)");
    }
    if (s_tevIdentSkip < 0)
    {
        const char* e = std::getenv("SCR_A134_TEV_IDENT_SKIP");
        s_tevIdentSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_tevIdentSkip)
            LOG_INFO("A134: TEV_IDENT_SKIP=1 (default) — identical TEV color/konst BP (0xE0–0xE7) as A5b nop");
    }
    if (s_tevOnBpFast < 0)
    {
        // SCR_A137_GX_DECODE_OPT is the programme alias; TEV_ONBP_FAST is the specific gate.
        const char* e = std::getenv("SCR_A137_TEV_ONBP_FAST");
        if (!e || !e[0]) e = std::getenv("SCR_A137_GX_DECODE_OPT");
        s_tevOnBpFast = (e && e[0] == '0') ? 0 : 1;
        if (s_tevOnBpFast)
            LOG_INFO("A137: TEV_ONBP_FAST=1 (default; SCR_A137_GX_DECODE_OPT) — TEV 0xE0–0xE7 color "
                     "skip / konst inline (no Render_OnBP; CommitReg + A134 identical-nop unchanged)");
        else
            LOG_INFO("A137: TEV_ONBP_FAST=0 — TEV OnBP via Render_OnBP");
    }
    if (s_nestedCpuOpt < 0)
    {
        const char* e = std::getenv("SCR_A140_NESTED_CPU_OPT");
        s_nestedCpuOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_nestedCpuOpt)
            LOG_INFO("A140: NESTED_CPU_OPT=1 (default) — sticky InputSnapshot + Flush prep reuse "
                     "(mat/pipe/tex/vp/VS) when gens match; ExpandGx reserve "
                     "(set SCR_A140_NESTED_CPU_OPT=0 to disable)");
        else
            LOG_INFO("A140: NESTED_CPU_OPT=0 — per-draw InputSnapshot + full Flush prep");
    }
    if (s_nestedFlushOpt < 0)
    {
        const char* e = std::getenv("SCR_A160_NESTED_FLUSH_OPT");
        s_nestedFlushOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_nestedFlushOpt)
            LOG_INFO("A160: NESTED_FLUSH_OPT=1 (default) — Flush prep sticky ignores XF mem gen "
                     "(requires xfRegGen); live FillVS+viewport; tex-only partial rebuild; "
                     "dirty-range SealXf (set SCR_A160_NESTED_FLUSH_OPT=0 for A140-strict)");
        else
            LOG_INFO("A160: NESTED_FLUSH_OPT=0 — A140-strict Flush prep + full SealXf");
    }
    if (s_decodeOpt < 0)
    {
        const char* e = std::getenv("SCR_A161_DECODE_OPT");
        s_decodeOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_decodeOpt)
            LOG_INFO("A161: DECODE_OPT=1 (default) — skip PackedSink per-vert memset; specialised "
                     "simple POS(+NRM/TEX0) packed decode incl. posMtx (set SCR_A161_DECODE_OPT=0 "
                     "to disable)");
        else
            LOG_INFO("A161: DECODE_OPT=0 — general DecodeInto + per-vert memset");
    }
    if (s_dlVtxCache < 0)
    {
        const char* e = std::getenv("SCR_A178_DL_VTX_CACHE");
        // Rejected: hitPct ~4–6%, unique regression — default OFF; =1 opt-in only.
        s_dlVtxCache = (e && e[0] == '1') ? 1 : 0;
        if (s_dlVtxCache)
            LOG_INFO("A178: DL_VTX_CACHE=1 (opt-in) — cache packed DecodePacked during A177 IR replay");
        else
            LOG_INFO("A178: DL_VTX_CACHE=0 (default) — rejected (low hit / unique regression); "
                     "set SCR_A178_DL_VTX_CACHE=1 to force");
    }
    if (s_a179Ident < 0)
    {
        const char* e = std::getenv("SCR_A179_IDENT_FAST");
        s_a179Ident = (e && e[0] == '0') ? 0 : 1;
        if (s_a179Ident)
            LOG_INFO("A179: IDENT_FAST=1 (default) — indexed XF identical-before-Flush (A107 parity) + "
                     "BP identical skip before PrepareWord (set SCR_A179_IDENT_FAST=0 to disable)");
        else
            LOG_INFO("A179: IDENT_FAST=0 — indexed XF flush-then-compare; BP always PrepareWord");
    }
    if (s_a181Immediate < 0)
    {
        const char* e = std::getenv("SCR_A181_IMMEDIATE_FLUSH");
        s_a181Immediate = (e && e[0] == '0') ? 0 : 1;
        if (s_a181Immediate)
            LOG_INFO("A181: IMMEDIATE_FLUSH=1 (default) — DX11-parity thin shell (ignore matGen; "
                     "VkGx_DrawIndexedImmediate) (set SCR_A181_IMMEDIATE_FLUSH=0 for A162 gate)");
        else
            LOG_INFO("A181: IMMEDIATE_FLUSH=0 — A162 matGen+pipeGen thin gate + DrawPacket only");
    }
    if (s_a183PipeThin < 0)
    {
        const char* e = std::getenv("SCR_A183_PIPE_THIN_REFRESH");
        s_a183PipeThin = (e && e[0] == '0') ? 0 : 1;
        if (s_a183PipeThin)
            LOG_INFO("A183: PIPE_THIN_REFRESH=1 (default) — pipeGen-only → SealPipeline+thin "
                     "(set SCR_A183_PIPE_THIN_REFRESH=0 for full miss)");
        else
            LOG_INFO("A183: PIPE_THIN_REFRESH=0 — pipeGen mismatch forces full Seal→Assemble");
    }
    if (s_a187Immediate < 0)
    {
        // A190: DX11 A4A is mandatory on Flush — always on (SCR_A187_GX_IMMEDIATE ignored).
        s_a187Immediate = 1;
        LOG_INFO("A190: DX11_A4A=1 — Flush→VkGx_DrawIndexedA4A only (no sealed SubmitDraw; "
                 "A187 superseded)");
    }
    if (s_a188BpGenSkip < 0)
    {
        // A191: A190 live Flush needs mat/pipe gens for A140 sticky (DX11 cheapness).
        // Default OFF; SCR_A188_BP_GEN_SKIP=1 opt-in (hurts mid unique under A190).
        const char* e = std::getenv("SCR_A188_BP_GEN_SKIP");
        s_a188BpGenSkip = (e && e[0] && e[0] != '0') ? 1 : 0;
        if (s_a188BpGenSkip)
            LOG_INFO("A188: BP_GEN_SKIP=1 — NativeBP skips mat/pipe generation bumps");
        else
            LOG_INFO("A188: BP_GEN_SKIP=0 (A191 default) — NativeBP bumps mat/pipe gens for A140");
    }
    if (s_thinFlush < 0)
    {
        const char* e = std::getenv("SCR_A162_THIN_FLUSH");
        s_thinFlush = (e && e[0] == '0') ? 0 : 1;
        if (s_thinFlush)
            LOG_INFO("A162: THIN_FLUSH=1 (default) — sticky Flush prep → SealGeom/Xf/Cmd + in-place "
                     "LastDrawPacket patch + direct VkGx_DrawPacket (set SCR_A162_THIN_FLUSH=0 for "
                     "full Seal→Assemble→Record→Execute)");
        else
            LOG_INFO("A162: THIN_FLUSH=0 — full Seal→Assemble→Record→Execute SubmitDraw");
    }
    if (s_stickyVsSkip < 0)
    {
        const char* e = std::getenv("SCR_A165_STICKY_VS_SKIP");
        s_stickyVsSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_stickyVsSkip)
            LOG_INFO("A165: STICKY_VS_SKIP=1 (default) — on A160 sticky prep skip FillVS when XF "
                     "mem gen unchanged (set SCR_A165_STICKY_VS_SKIP=0 to always FillVS)");
        else
            LOG_INFO("A165: STICKY_VS_SKIP=0 — always FillVS on A160 sticky hits");
    }
    if (s_stickyPsSkip < 0)
    {
        const char* e = std::getenv("SCR_A166_STICKY_PS_SKIP");
        s_stickyPsSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_stickyPsSkip)
            LOG_INFO("A166: STICKY_PS_SKIP=1 (default) — skip FillPS when TEV/konst/fog/tex-dim "
                     "fingerprint matches (set SCR_A166_STICKY_PS_SKIP=0 to always FillPS)");
        else
            LOG_INFO("A166: STICKY_PS_SKIP=0 — always FillPS");
    }
    if (s_xfImmIdenticalSkip < 0)
    {
        const char* e = std::getenv("SCR_A107_XF_IMM_IDENTICAL_SKIP");
        s_xfImmIdenticalSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_xfImmIdenticalSkip)
            LOG_INFO("A107: XF_IMM_IDENTICAL_SKIP=1 (default) — Imm XF early-out when NativeTransform "
                     "unchanged (no Flush/WriteWords/OnXF); typed ApplyXf uses A104 empty-flush skip");
    }
    if (s_xfImmFifoBeFuse < 0)
    {
        const char* e = std::getenv("SCR_A108_XF_IMM_FIFO_BE_FUSE");
        s_xfImmFifoBeFuse = (e && e[0] == '0') ? 0 : 1;
        if (s_xfImmFifoBeFuse)
            LOG_INFO("A108: XF_IMM_FIFO_BE_FUSE=1 (default) — FIFO 0x10 memcpy+bswap BE convert + "
                     "forced write for non-identical Imm XF; typed Forced write enabled");
    }
    if (s_xfSealReuse < 0)
    {
        const char* e = std::getenv("SCR_A109_XF_SEAL_REUSE");
        s_xfSealReuse = (e && e[0] == '0') ? 0 : 1;
        if (s_xfSealReuse)
            LOG_INFO("A109: XF_SEAL_REUSE=1 (default) — SealXf skips memcpy when XF generation matches "
                     "shared snap (A7r Sync execute unchanged; deferred Execute unsafe)");
    }
    if (s_matSealReuse < 0)
    {
        const char* e = std::getenv("SCR_A110_MAT_SEAL_REUSE");
        s_matSealReuse = (e && e[0] == '0') ? 0 : 1;
        if (s_matSealReuse)
            LOG_INFO("A110: MAT_SEAL_REUSE=1 (default) — MaterialIsSealed matches without pre-filled "
                     "shaderParams (vs/ps equality); skips redundant FromLegacyConstants/IR");
    }
    if (s_pipeSealReuse < 0)
    {
        const char* e = std::getenv("SCR_A111_PIPE_SEAL_REUSE");
        s_pipeSealReuse = (e && e[0] == '0') ? 0 : 1;
        if (s_pipeSealReuse)
            LOG_INFO("A111: PIPE_SEAL_REUSE=1 (default) — SealPipeline sticky Description reuse when "
                     "StateSnapshot+shader+layout+topo+RT match; Flush skips PipelineSnap copy on same gen");
    }
    if (s_matMissReuse < 0)
    {
        const char* e = std::getenv("SCR_A112_MAT_MISS_REUSE");
        s_matMissReuse = (e && e[0] == '0') ? 0 : 1;
        if (s_matMissReuse)
            LOG_INFO("A112: MAT_MISS_REUSE=1 (default) — SealMaterial miss-path reuses HostShaderIdentity "
                     "Program + sticky FromLegacyConstants when vs/ps match");
    }
    if (s_asmReuse < 0)
    {
        const char* e = std::getenv("SCR_A113_ASM_REUSE");
        s_asmReuse = (e && e[0] == '0') ? 0 : 1;
        if (s_asmReuse)
            LOG_INFO("A113: ASM_REUSE=1 (default) — AssembleDrawPacket sticky Layout/RT reuse; "
                     "SubmitDraw assembles into LastDrawPacket");
    }
    if (s_matSlotFast < 0)
    {
        const char* e = std::getenv("SCR_A114_MAT_SLOT_FAST");
        s_matSlotFast = (e && e[0] == '0') ? 0 : 1;
        if (s_matSlotFast)
            LOG_INFO("A114: MAT_SLOT_FAST=1 (default) — SealMaterial params-only Apply + vs/ps-first "
                     "ParamsMatchSlot; skip GxKeysFromSnapshot when Flush keys present");
    }
    if (s_sealOpt < 0)
    {
        const char* e = std::getenv("SCR_A115_SEAL_OPT");
        s_sealOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_sealOpt)
            LOG_INFO("A115: SEAL_OPT=1 (default) — trusted index skip + layout reuse + sticky DrawCommand "
                     "+ AssembleDrawPacket memset skip");
    }
    if (s_retainReuse < 0)
    {
        const char* e = std::getenv("SCR_A116_RETAIN_REUSE");
        s_retainReuse = (e && e[0] == '0') ? 0 : 1;
        if (s_retainReuse)
            LOG_INFO("A116: RETAIN_REUSE=1 (default) — BuildPacketRetains sticky table + geom/XF patch "
                     "when stable packet identity matches");
    }
    if (s_packetCopyOpt < 0)
    {
        const char* e = std::getenv("SCR_A117_PACKET_COPY_OPT");
        s_packetCopyOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_packetCopyOpt)
            LOG_INFO("A117: PACKET_COPY_OPT=1 (default) — skip LastDrawPacket tex payload copy when "
                     "identity matches; sticky retain in-place geom/XF patch");
    }
    if (s_matSealOpt < 0)
    {
        const char* e = std::getenv("SCR_A118_MATERIAL_SEAL_OPT");
        s_matSealOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_matSealOpt)
            LOG_INFO("A118: MATERIAL_SEAL_OPT=1 (default) — SealMaterial miss-path: skip sticky "
                     "param memcmp on MissVsPs, bulk FromLegacyConstants, last-slot match/reuse");
    }
    if (s_vkExecOpt < 0)
    {
        const char* e = std::getenv("SCR_A119_VK_EXEC_OPT");
        s_vkExecOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_vkExecOpt)
            LOG_INFO("A119: VK_EXEC_OPT=1 (default) — skip FNV IR hash when interned Program* unchanged");
    }
    if (s_vkDescOpt < 0)
    {
        const char* e = std::getenv("SCR_A120_VK_DESCRIPTOR_OPT");
        s_vkDescOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_vkDescOpt)
            LOG_INFO("A120: VK_DESCRIPTOR_OPT=1 (default) — bulk dynUbo serialize + skip "
                     "sticky params/bindings refresh (partial set reuse retained)");
    }
    if (s_vkTexOpt < 0)
    {
        const char* e = std::getenv("SCR_A121_VK_TEXTURE_OPT");
        s_vkTexOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_vkTexOpt)
            LOG_INFO("A121: VK_TEXTURE_OPT=1 (default) — CB-local sticky image-view+sampler "
                     "reuse (key+contentHash+samp; EFB always resolved)");
    }
    if (s_prof < 0)
    {
        // A83: default-on indexed XF must not force always-on host profiling.
        const char* e = std::getenv("SCR_A5A_PROF");
        const char* e2 = std::getenv("SCR_A5B_PROF");
        const char* e3 = std::getenv("SCR_A5C_BP_PROFILE");
        s_prof = (e && e[0] && e[0] != '0') || (e2 && e2[0] && e2[0] != '0') || (e3 && e3[0] == '1') ? 1
                                                                                                      : 0;
        s_decodeProf = (e2 && e2[0] == '1') || s_prof ? 1 : 0;
    }
    __atomic_store_n(&g_gfxNativeProfFlag, s_prof > 0 ? 1 : 0, __ATOMIC_RELAXED);
    __atomic_store_n(&g_gfxNativeDecodeProfFlag, s_decodeProf > 0 ? 1 : 0, __ATOMIC_RELAXED);
    s_flagsReady.store(1, std::memory_order_release);
}

inline void EnsureFlags()
{
    if (s_flagsReady.load(std::memory_order_acquire)) [[likely]]
        return;
    EnsureFlagsSlow();
}

bool ReserveSlot(uint32_t& outW)
{
    GX_FifoPublishPending();
    // A99: never take s_gpuLock while waiting for typed space — holding the lock
    // prevents GpuThread from draining the typed queue (especially on an empty ring).
    for (int attempt = 0; attempt < 256; attempt++)
    {
        const uint32_t w = s_typedW.load(std::memory_order_relaxed);
        const uint32_t r = s_typedR.load(std::memory_order_acquire);
        if (w - r < kTypedCap)
        {
            outW = w;
            return true;
        }
        GX_FifoPublishPending();
        GX_FifoWakeGpu();
        for (int y = 0; y < 256 && (s_typedW.load(std::memory_order_relaxed) -
                                    s_typedR.load(std::memory_order_acquire)) >= kTypedCap;
             y++)
            YieldProcessor();
    }
    const uint32_t w = s_typedW.load(std::memory_order_relaxed);
    const uint32_t r = s_typedR.load(std::memory_order_acquire);
    if (w - r >= kTypedCap) return false;
    outW = w;
    return true;
}

bool EnqueueXf(uint32_t addr, uint32_t count, const uint32_t* hostWords)
{
    if (count == 0 || count > kXfWordsMax || !hostWords) return false;
    const uint64_t tProf = Perf_FifoProfEnabled() ? MonoNs() : 0;
    EnsureFlags();
    uint32_t w = 0;
    if (!ReserveSlot(w)) return false;
    const size_t after = GX_FifoBytesWritten();
    TypedCmd& slot = s_typed[w % kTypedCap];
    slot.kind = TypedKind::Xf;
    slot.afterFifoW = after;
    slot.addr = addr;
    slot.count = count;
    std::memcpy(slot.words, hostWords, count * sizeof(uint32_t));
    s_typedW.store(w + 1, std::memory_order_release);
    GX_FifoWakeGpu();
    const uint32_t avoided = 5u + 4u * count;
    GX_FifoSkipPipeBytes(avoided);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directXf++;
        s_stats.fifoBytesAvoided += avoided;
    }
    if (tProf) Perf_NoteTypedEnqueue(0, MonoNs() - tProf);
    return true;
}

bool EnqueueBpWord(uint32_t word)
{
    const uint64_t tProf = Perf_FifoProfEnabled() ? MonoNs() : 0;
    EnsureFlags();
    uint32_t w = 0;
    if (!ReserveSlot(w)) return false;
    const size_t after = GX_FifoBytesWritten();
    TypedCmd& slot = s_typed[w % kTypedCap];
    slot.kind = TypedKind::Bp;
    slot.afterFifoW = after;
    slot.addr = word;
    slot.count = 0;
    s_typedW.store(w + 1, std::memory_order_release);
    GX_FifoWakeGpu();
    constexpr uint32_t kAvoided = 5u; // 0x61 + u32
    GX_FifoSkipPipeBytes(kAvoided);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBp++;
        s_stats.fifoBytesAvoided += kAvoided;
    }
    GxShadow_NoteDirectBp(word >> 24);
    if (tProf) Perf_NoteTypedEnqueue(1, MonoNs() - tProf);
    return true;
}

void ApplyXf(const TypedCmd& c)
{
    const uint64_t t0 = GfxNative_ProfEnabled() ? MonoNs() : 0;
    // A107: shared Imm XF apply (flush policy + identical OnXF skip) with FIFO 0x10.
    GX_ApplyXfImmHost(c.addr, c.count, c.words, /*fromTyped=*/true);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.typedApplyNs += MonoNs() - t0;
    }
}

void ApplyBp(const TypedCmd& c)
{
    const uint64_t t0 = GfxNative_ProfEnabled() ? MonoNs() : 0;
    GX_ApplyBpWord(c.addr);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.typedApplyNs += MonoNs() - t0;
    }
}

void ApplyXfIdx(const TypedCmd& c)
{
    const uint64_t t0 = GfxNative_ProfEnabled() ? MonoNs() : 0;
    GfxNativeIndexedXfCmd cmd{};
    cmd.array = (int)c.words[0];
    cmd.index = c.words[1];
    cmd.size = c.count;
    cmd.xfAddr = c.addr & 0xFFF;
    cmd.op = GfxNative_IndexedXfOpOfArray(cmd.array);
    GfxNative_ApplyIndexedXfCmd(cmd);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.typedApplyNs += MonoNs() - t0;
    }
}

bool EnqueueXfIdx(int array, uint32_t index, uint32_t size, uint32_t xfAddr)
{
    GfxNativeIndexedXfCmd cmd{};
    cmd.op = GfxNative_IndexedXfOpOfArray(array);
    cmd.array = array;
    cmd.index = index;
    cmd.size = size;
    cmd.xfAddr = xfAddr & 0xFFF;
    return GfxNative_EnqueueIndexedXfCmd(cmd);
}

inline uint32_t GuestU32(uint32_t ea)
{
    const uint8_t* p = PhysPtr(ea);
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

inline void StoreGuestU32(uint32_t ea, uint32_t v)
{
    uint8_t* p = PhysPtr(ea);
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

inline void StoreGuestU16(uint32_t ea, uint16_t v)
{
    uint8_t* p = PhysPtr(ea);
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

inline uint32_t GxDataEa()
{
    // Prefer live __GXData pointer (sdata2); fall back to SNCP8P BSS object.
    const uint32_t p = GuestU32(kSncp8pGxDataPtrEa);
    return p ? p : kSncp8pGxDataEa;
}

inline uint32_t Rotl(uint32_t v, uint32_t n) { return (v << n) | (v >> (32 - n)); }

inline uint32_t Cntlzw(uint32_t v)
{
    if (!v) return 32;
    uint32_t n = 0;
    if ((v >> 16) == 0) { n += 16; v <<= 16; }
    if ((v >> 24) == 0) { n += 8; v <<= 8; }
    if ((v >> 28) == 0) { n += 4; v <<= 4; }
    if ((v >> 30) == 0) { n += 2; v <<= 2; }
    if ((v >> 31) == 0) n += 1;
    return n;
}

enum class BpKind : uint8_t { Blend, Z, Tev, PeBit };

bool DirectOrOriginalBp(PPCContext& ctx, uint8_t* base, uint32_t word, GA orig, BpKind kind)
{
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return false;
    }
    if (!EnqueueBpWord(word))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return false;
    }
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        if (kind == BpKind::Blend) s_stats.directBpBlend++;
        else if (kind == BpKind::Z) s_stats.directBpZ++;
        else if (kind == BpKind::Tev) s_stats.directBpTev++;
        else s_stats.directBpPeBit++;
    }
    return true;
}

void ClearDirty(uint32_t gx)
{
    StoreGuestU16(gx + kGxDirtyFlagsOff, 0);
}
} // namespace

bool GfxNative_DirectEnabled()
{
    EnsureFlags();
    return s_direct != 0;
}

bool GfxNative_DirectBpEnabled()
{
    EnsureFlags();
    return s_directBp != 0;
}

bool GfxNative_DirectHotEnabled()
{
    EnsureFlags();
    return s_directHot != 0;
}

bool GfxNative_DirectKselEnabled()
{
    EnsureFlags();
    return s_directKsel != 0;
}

bool GfxNative_DirectTexObjEnabled()
{
    EnsureFlags();
    return s_directTexObj != 0;
}

bool GfxNative_DirectIndexedXfEnabled()
{
    EnsureFlags();
    return s_directIdxXf != 0;
}

bool GfxNative_DirectIndexedXfExtEnabled()
{
    EnsureFlags();
    return s_directIdxXfExt != 0;
}

GfxNativeIndexedXfCmd GfxNative_MakeIndexedXfFromFifo(uint8_t op, uint32_t word)
{
    GfxNativeIndexedXfCmd cmd{};
    cmd.op = op;
    cmd.array = GfxNative_IndexedXfArrayOfOp(op);
    cmd.index = word >> 16;
    cmd.size = ((word >> 12) & 0xF) + 1;
    cmd.xfAddr = word & 0xFFF;
    return cmd;
}

GfxNativeIndexedXfCmd GfxNative_MakeTexMtxIndx(uint16_t index, uint32_t texIdx, uint8_t type)
{
    // libogc GX_LoadTexMtxIdx — size field stores (words-1): 11→12 or 7→8.
    GfxNativeIndexedXfCmd cmd{};
    cmd.op = 0x30;
    cmd.array = 14;
    cmd.index = index;
    cmd.size = (type == 1u) ? 8u : 12u;
    if (texIdx < 0x40u)
        cmd.xfAddr = (texIdx << 2) & 0xFFF;
    else
        cmd.xfAddr = (0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF;
    return cmd;
}

GfxNativeIndexedXfCmd GfxNative_MakeLightObjIndx(uint16_t index, uint8_t litId)
{
    // libogc GX_LoadLightObjIdx — 16 words at 0x600 | (litId << 4).
    GfxNativeIndexedXfCmd cmd{};
    cmd.op = 0x38;
    cmd.array = 15;
    cmd.index = index;
    cmd.size = 16;
    cmd.xfAddr = (0x600u | ((uint32_t)(litId & 7u) << 4)) & 0xFFF;
    return cmd;
}

bool GfxNative_EnqueueIndexedXfCmd(const GfxNativeIndexedXfCmd& in)
{
    EnsureFlags();
    GfxNativeIndexedXfCmd cmd = in;
    if (cmd.array < 0 || cmd.array >= 16 || cmd.size == 0 || cmd.size > 16) return false;
    if (!cmd.op) cmd.op = GfxNative_IndexedXfOpOfArray(cmd.array);
    if (cmd.array == 14 || cmd.array == 15)
    {
        if (!s_directIdxXfExt) return false;
    }
    else if (cmd.array == 12 || cmd.array == 13)
    {
        if (!s_directIdxXf) return false;
    }
    uint32_t w = 0;
    if (!ReserveSlot(w)) return false;
    const size_t after = GX_FifoBytesWritten();
    TypedCmd& slot = s_typed[w % kTypedCap];
    slot.kind = TypedKind::XfIdx;
    slot.afterFifoW = after;
    slot.addr = cmd.xfAddr & 0xFFF;
    slot.count = cmd.size;
    slot.words[0] = (uint32_t)cmd.array;
    slot.words[1] = cmd.index;
    s_typedW.store(w + 1, std::memory_order_release);
    GX_FifoWakeGpu();
    constexpr uint32_t kAvoided = 5u; // opcode + BE32 word
    GX_FifoSkipPipeBytes(kAvoided);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directIdxXf++;
        s_stats.directXf++;
        s_stats.fifoBytesAvoided += kAvoided;
        if (cmd.array == 12) s_stats.directIdxPos++;
        else if (cmd.array == 13) s_stats.directIdxNrm++;
        else if (cmd.array == 14) s_stats.directIdxTex++;
        else if (cmd.array == 15) s_stats.directIdxLight++;
    }
    return true;
}

bool GfxNative_ResolveIndexedXfCp(GfxNativeIndexedXfCmd& cmd)
{
    const uint64_t t0 = GfxNative_ProfEnabled() ? MonoNs() : 0;
    if (cmd.array < 0 || cmd.array >= 16 || cmd.size == 0 || cmd.size > 16)
    {
        AtomicAddU64(s_stats.idxXfInvalid, 1);
        cmd.cpResolved = 0;
        return false;
    }
    cmd.arrayBase = g_gx.cp[CP_ARRAY_BASE + cmd.array];
    cmd.stride = g_gx.cp[CP_ARRAY_STRIDE + cmd.array];
    cmd.guestEa = cmd.arrayBase + cmd.index * cmd.stride;
    cmd.xfAddr &= 0xFFF;
    if (!cmd.op) cmd.op = GfxNative_IndexedXfOpOfArray(cmd.array);
    cmd.cpResolved = 1;
    if (GfxNative_ProfEnabled())
        AtomicAddU64(s_stats.idxXfCpResolveNs, MonoNs() - t0);
    return true;
}

bool GfxNative_ExecuteIndexedXfNative(const GfxNativeIndexedXfCmd& cmd)
{
    if (!cmd.cpResolved)
    {
        AtomicAddU64(s_stats.idxXfUnresolved, 1);
        return false;
    }
    if (cmd.array < 0 || cmd.array >= 16 || cmd.size == 0 || cmd.size > 16)
    {
        AtomicAddU64(s_stats.idxXfInvalid, 1);
        return false;
    }
    GX_ExecuteIndexedXfResolved(cmd);
    return true;
}

void GfxNative_ApplyIndexedXfCmd(const GfxNativeIndexedXfCmd& in)
{
    // A93: Resolve CP at ordered apply (A84 watermark already satisfied), then native execute.
    // Does not enter GX_ApplyIndexedXf (compat/oracle entry).
    const uint64_t tPrep0 = GfxNative_ProfEnabled() ? MonoNs() : 0;
    GfxNativeIndexedXfCmd cmd = in;
    if (!GfxNative_ResolveIndexedXfCp(cmd))
        return;
    const uint64_t resolveNs = GfxNative_ProfEnabled() ? (MonoNs() - tPrep0) : 0;
    if (!GfxNative_ExecuteIndexedXfNative(cmd))
        return;
    GfxNative_NoteIndexedXfNativeApply(cmd.array, resolveNs, resolveNs);
}

bool GfxNative_IndexedXfPlaybackOptEnabled()
{
    EnsureFlags();
    return s_idxXfPlayback != 0;
}

bool GfxNative_IndexedXfApplyOptEnabled()
{
    EnsureFlags();
    return s_idxXfApply != 0;
}

bool GfxNative_IndexedXfDispatchOptEnabled()
{
    EnsureFlags();
    return s_idxXfDispatch != 0;
}

bool GfxNative_IndexedXfFlushOptEnabled()
{
    EnsureFlags();
    return s_idxXfFlushOpt != 0;
}

bool GfxNative_BpDispatchOptEnabled()
{
    EnsureFlags();
    return s_bpDispatch != 0;
}

bool GfxNative_BpBurstApplyEnabled()
{
    EnsureFlags();
    return s_bpBurstApply != 0;
}

bool GfxNative_XfImmFlushSkipEnabled()
{
    EnsureFlags();
    return s_xfImmFlushSkip != 0;
}

bool GfxNative_BpEmptyFlushSkipEnabled()
{
    EnsureFlags();
    return s_bpEmptyFlushSkip != 0;
}

bool GfxNative_BpOnBpSkipEnabled()
{
    EnsureFlags();
    return s_bpOnBpSkip != 0;
}

bool GfxNative_TevIdentSkipEnabled()
{
    EnsureFlags();
    return s_tevIdentSkip != 0;
}

bool GfxNative_TevOnBpFastEnabled()
{
    EnsureFlags();
    return s_tevOnBpFast != 0;
}

bool GfxNative_NestedCpuOptEnabled()
{
    EnsureFlags();
    return s_nestedCpuOpt != 0;
}

bool GfxNative_NestedFlushOptEnabled()
{
    EnsureFlags();
    return s_nestedFlushOpt != 0;
}

bool GfxNative_DecodeOptEnabled()
{
    EnsureFlags();
    return s_decodeOpt != 0;
}

bool GfxNative_DlVtxCacheEnabled()
{
    EnsureFlags();
    return s_dlVtxCache != 0;
}

bool GfxNative_IdxXfIdentFlushSkipEnabled()
{
    EnsureFlags();
    return s_a179Ident != 0;
}

bool GfxNative_BpIdentFastEnabled()
{
    EnsureFlags();
    return s_a179Ident != 0;
}

bool GfxNative_ImmediateFlushEnabled()
{
    EnsureFlags();
    return s_a181Immediate != 0;
}

bool GfxNative_PipeThinRefreshEnabled()
{
    EnsureFlags();
    return s_a183PipeThin != 0;
}

bool GfxNative_GxImmediateEnabled()
{
    EnsureFlags();
    return s_a187Immediate != 0;
}

bool GfxNative_BpGenSkipEnabled()
{
    EnsureFlags();
    return s_a188BpGenSkip != 0;
}

bool GfxNative_ThinFlushEnabled()
{
    EnsureFlags();
    return s_thinFlush != 0;
}

bool GfxNative_StickyVsSkipEnabled()
{
    EnsureFlags();
    return s_stickyVsSkip != 0;
}

bool GfxNative_StickyPsSkipEnabled()
{
    EnsureFlags();
    return s_stickyPsSkip != 0;
}

bool GfxNative_XfImmIdenticalSkipEnabled()
{
    EnsureFlags();
    return s_xfImmIdenticalSkip != 0;
}

bool GfxNative_XfImmFifoBeFuseEnabled()
{
    EnsureFlags();
    return s_xfImmFifoBeFuse != 0;
}

bool GfxNative_XfSealReuseEnabled()
{
    EnsureFlags();
    return s_xfSealReuse != 0;
}

bool GfxNative_MatSealReuseEnabled()
{
    EnsureFlags();
    return s_matSealReuse != 0;
}

bool GfxNative_PipeSealReuseEnabled()
{
    EnsureFlags();
    return s_pipeSealReuse != 0;
}

bool GfxNative_MatMissReuseEnabled()
{
    EnsureFlags();
    return s_matMissReuse != 0;
}

bool GfxNative_AsmReuseEnabled()
{
    EnsureFlags();
    return s_asmReuse != 0;
}

bool GfxNative_MatSlotFastEnabled()
{
    EnsureFlags();
    return s_matSlotFast != 0;
}

bool GfxNative_SealOptEnabled()
{
    EnsureFlags();
    return s_sealOpt != 0;
}

bool GfxNative_RetainReuseEnabled()
{
    EnsureFlags();
    return s_retainReuse != 0;
}

bool GfxNative_PacketCopyOptEnabled()
{
    EnsureFlags();
    return s_packetCopyOpt != 0;
}

bool GfxNative_MatSealOptEnabled()
{
    EnsureFlags();
    return s_matSealOpt != 0;
}

bool GfxNative_VkExecOptEnabled()
{
    EnsureFlags();
    return s_vkExecOpt != 0;
}

bool GfxNative_VkDescriptorOptEnabled()
{
    EnsureFlags();
    return s_vkDescOpt != 0;
}

bool GfxNative_VkTextureOptEnabled()
{
    EnsureFlags();
    return s_vkTexOpt != 0;
}

int g_gfxNativeProfFlag = -1, g_gfxNativeDecodeProfFlag = -1;

bool GfxNative_ProfEnabledSlow()
{
    EnsureFlags();
    return s_prof != 0;
}

bool GfxNative_DecodeProfEnabledSlow()
{
    EnsureFlags();
    return s_decodeProf != 0;
}

bool GfxNative_TypedReady(size_t fifoBytesDecoded)
{
    const uint32_t r = s_typedR.load(std::memory_order_relaxed);
    const uint32_t w = s_typedW.load(std::memory_order_acquire);
    if (r == w) return false;
    return s_typed[r % kTypedCap].afterFifoW <= fifoBytesDecoded;
}

uint32_t GfxNative_TypedPending()
{
    const uint32_t w = s_typedW.load(std::memory_order_acquire);
    const uint32_t r = s_typedR.load(std::memory_order_acquire);
    return w - r;
}

const GfxNativeStats& GfxNative_Stats() { return s_stats; }

void GfxNative_StatsReset()
{
    std::lock_guard lk(s_statsMu);
    s_stats = {};
    GxShadow_Reset();
}

void GfxNative_LogStats(const char* tag)
{
    const GfxNativeStats& s = s_stats;
    LOG_INFO("A5e-{}: fifoIn={} topDecoded={} dlDecoded={} cmds={} draws={} dl={} xf={} bp={} bpNop={} cp={} "
             "directXf={} pos={} nrm={} tex={} directBp={} blend={} z={} tev={} peBit={} "
             "flush={} flushSkip={} scale={} inval={} ksel={} texObj={} texObjBp={} tlut={} "
             "idxXf={} idxPos={} idxNrm={} idxTex={} idxLight={} "
             "fallback={} dlRec={} avoided={} "
             "gatherMs={:.1f} topDecodeMs={:.1f} nestDecodeMs={:.1f} typedMs={:.1f} "
             "catMs cp={:.1f} xfImm={:.1f} xfIdx={:.1f} bp={:.1f} dl={:.1f} draw={:.1f}",
             tag ? tag : "stats", s.fifoBytesIn, s.fifoBytesDecoded, s.dlBytesDecoded, s.cmdsDecoded, s.drawOps,
             s.dlCalls, s.xfLoads, s.bpLoads, s.bpNop, s.cpLoads, s.directXf, s.directPos, s.directNrm, s.directTex,
             s.directBp, s.directBpBlend, s.directBpZ, s.directBpTev, s.directBpPeBit, s.directBpFlush,
             s.directBpFlushSkip, s.directBpScale, s.directBpInval, s.directBpKsel, s.directTexObj,
             s.directTexObjBp, s.directTlut, s.directIdxXf, s.directIdxPos, s.directIdxNrm, s.directIdxTex,
             s.directIdxLight, s.directFallback, s.directDlRecord, s.fifoBytesAvoided, s.gatherNs / 1e6,
             s.decodeNs / 1e6, s.decodeNestedNs / 1e6, s.typedApplyNs / 1e6,
             s.catNs[(size_t)GfxDecodeCat::Cp] / 1e6, s.catNs[(size_t)GfxDecodeCat::XfImm] / 1e6,
             s.catNs[(size_t)GfxDecodeCat::XfIdx] / 1e6, s.catNs[(size_t)GfxDecodeCat::Bp] / 1e6,
             s.catNs[(size_t)GfxDecodeCat::DlCall] / 1e6, s.catNs[(size_t)GfxDecodeCat::Draw] / 1e6);
    LOG_INFO("A5h-{}: fifoIdx op20={} op28={} op30={} op38={} top={} dl={} flushCall={} flushSkip={}",
             tag ? tag : "stats", s.fifoIdxOp20, s.fifoIdxOp28, s.fifoIdxOp30, s.fifoIdxOp38, s.fifoIdxTop,
             s.fifoIdxDl, s.idxXfFlushCall, s.idxXfFlushSkip);
    LOG_INFO("A5i-{}: idxApply={} guestBytes={} identical={} changed={} applyMs={:.1f} guestMs={:.1f} "
             "onXfMs={:.1f} flushMs={:.1f}",
             tag ? tag : "stats", s.idxXfApply, s.idxXfGuestBytes, s.idxXfIdentical, s.idxXfChanged,
             s.idxXfApplyNs / 1e6, s.idxXfGuestNs / 1e6, s.idxXfOnXfNs / 1e6, s.idxXfFlushNs / 1e6);
    LOG_INFO("A93-{}: nativeApply={} nativeTex={} nativeLight={} compatApply={} invalid={} unresolved={} "
             "cpResolveMs={:.3f} nativePrepMs={:.3f}",
             tag ? tag : "stats", s.idxXfNativeApply, s.idxXfNativeTex, s.idxXfNativeLight, s.idxXfCompatApply,
             s.idxXfInvalid, s.idxXfUnresolved, s.idxXfCpResolveNs / 1e6, s.idxXfNativePrepNs / 1e6);
    {
        const NativeTransform::Stats& nt = NativeTransform::GetStats();
        LOG_INFO("A94-{}: regWrites={} regWords={} regReads={} regInvalid={} regIdentSkip={} "
                 "drawBindNative={} drawBindLegacy={}",
                 tag ? tag : "stats", nt.regWrites, nt.regWordsWritten, nt.regReads, nt.regInvalid,
                 nt.regIdenticalSkips, nt.drawBindNative, nt.drawBindLegacy);
    }
    {
        const NativeBP::Stats& bp = NativeBP::GetStats();
        LOG_INFO("A97-{}: bpWrites={} bpMask={} bpMasked={} bpIdentSkip={} bpInvalid={} semanticUp={} "
                 "semanticNoop={} matCap={} pipeCap={} gen={} matGen={} pipeGen={}",
                 tag ? tag : "stats", bp.writes, bp.maskWrites, bp.maskedWrites, bp.identicalSkips, bp.invalid,
                 bp.semanticUpdates, bp.semanticNoops, bp.materialCaptures,
                 bp.pipelineCaptures, bp.generation, bp.materialGeneration, bp.pipelineGeneration);
    }
    LOG_INFO("A5j-{}: dispatchRuns={} dispatchCmds={} dispatchMs={:.1f} noteMs={:.1f} "
             "xfIdxInclusiveMs={:.1f}",
             tag ? tag : "stats", s.idxXfDispatchRuns, s.idxXfDispatchCmds, s.idxXfDispatchNs / 1e6,
             s.idxXfNoteNs / 1e6, s.catNs[(size_t)GfxDecodeCat::XfIdx] / 1e6);
    LOG_INFO("A104-{}: bpDispatchCmds={} bpDispatchMs={:.1f} bpHandlerMs={:.1f} bpFlushMs={:.1f} bpOnBpMs={:.1f}",
             tag ? tag : "stats", s.bpDispatchCmds, s.bpDispatchNs / 1e6, s.bpHandlerNs / 1e6,
             s.bpFlushNs / 1e6, s.bpOnBpNs / 1e6);
    {
        const uint64_t syncOps = s.a173SyncGpuHit + s.a173SyncGpuMiss;
        LOG_INFO("A173-{}: burst={} runs={} cmds={} pendingStart={} flushes={} syncHit={} syncMiss={} "
                 "syncHitPct={:.1f}%",
                 tag ? tag : "stats", GfxNative_BpBurstApplyEnabled() ? 1 : 0, s.a173BpBurstRuns,
                 s.a173BpBurstCmds, s.a173BpBurstPending, s.a173BpBurstFlushes, s.a173SyncGpuHit,
                 s.a173SyncGpuMiss,
                 syncOps ? (100.0 * (double)s.a173SyncGpuHit / (double)syncOps) : 0.0);
    }
    GxDl_LogStats(tag);
    LOG_INFO("A122-{}: bpEmptyFlushCall={} bpEmptyFlushSkip={} skipPct={:.1f}%",
             tag ? tag : "stats", s.bpEmptyFlushCall, s.bpEmptyFlushSkip,
             (s.bpEmptyFlushCall + s.bpEmptyFlushSkip)
                 ? (100.0 * (double)s.bpEmptyFlushSkip /
                    (double)(s.bpEmptyFlushCall + s.bpEmptyFlushSkip))
                 : 0.0);
    LOG_INFO("A133-{}: onBpCall={} onBpSkip={} skipPct={:.1f}% onBpMs={:.1f} onBpSkipOpt={}",
             tag ? tag : "stats", s.bpOnBpCall, s.bpOnBpSkip,
             (s.bpOnBpCall + s.bpOnBpSkip)
                 ? (100.0 * (double)s.bpOnBpSkip / (double)(s.bpOnBpCall + s.bpOnBpSkip))
                 : 0.0,
             s.bpOnBpNs / 1e6, GfxNative_BpOnBpSkipEnabled() ? 1 : 0);
    LOG_INFO("A134-{}: tevIdentNop={} bpNop={} tevIdentOpt={}", tag ? tag : "stats", s.tevIdentNop, s.bpNop,
             GfxNative_TevIdentSkipEnabled() ? 1 : 0);
    LOG_INFO("A137-{}: tevColorSkip={} tevKonstInline={} tevOnBpFast={} onBpCall={} onBpMs={:.1f}",
             tag ? tag : "stats", s.a137TevColorSkip, s.a137TevKonstInline,
             GfxNative_TevOnBpFastEnabled() ? 1 : 0, s.bpOnBpCall, s.bpOnBpNs / 1e6);
    {
        const uint64_t snapOps = s.a140InputSnapHit + s.a140InputSnapMiss;
        const uint64_t prepOps = s.a140FlushPrepHit + s.a140FlushPrepMiss;
        LOG_INFO("A140-{}: opt={} snapHit={} snapMiss={} snapPct={:.1f}% prepHit={} prepMiss={} "
                 "prepPct={:.1f}% bpFlushMs={:.1f} drawCatMs={:.1f}",
                 tag ? tag : "stats", GfxNative_NestedCpuOptEnabled() ? 1 : 0, s.a140InputSnapHit,
                 s.a140InputSnapMiss,
                 snapOps ? (100.0 * (double)s.a140InputSnapHit / (double)snapOps) : 0.0,
                 s.a140FlushPrepHit, s.a140FlushPrepMiss,
                 prepOps ? (100.0 * (double)s.a140FlushPrepHit / (double)prepOps) : 0.0,
                 s.bpFlushNs / 1e6, s.catNs[(size_t)GfxDecodeCat::Draw] / 1e6);
        const uint64_t a160Ops =
            s.a160FlushPrepFull + s.a160FlushPrepTexPartial + s.a160FlushPrepMiss;
        LOG_INFO("A160-{}: opt={} full={} texPartial={} miss={} fullPct={:.1f}% reusePct={:.1f}% "
                 "bpFlushMs={:.1f} drawCatMs={:.1f}",
                 tag ? tag : "stats", GfxNative_NestedFlushOptEnabled() ? 1 : 0, s.a160FlushPrepFull,
                 s.a160FlushPrepTexPartial, s.a160FlushPrepMiss,
                 a160Ops ? (100.0 * (double)s.a160FlushPrepFull / (double)a160Ops) : 0.0,
                 a160Ops ? (100.0 * (double)(s.a160FlushPrepFull + s.a160FlushPrepTexPartial) /
                            (double)a160Ops)
                         : 0.0,
                 s.bpFlushNs / 1e6, s.catNs[(size_t)GfxDecodeCat::Draw] / 1e6);
        const uint64_t a161Verts = s.a161DecodeFastVerts + s.a161DecodeSlowVerts;
        LOG_INFO("A161-{}: opt={} fastDraws={} fastVerts={} slowDraws={} slowVerts={} fastPct={:.1f}% "
                 "drawCatMs={:.1f}",
                 tag ? tag : "stats", GfxNative_DecodeOptEnabled() ? 1 : 0, s.a161DecodeFastDraws,
                 s.a161DecodeFastVerts, s.a161DecodeSlowDraws, s.a161DecodeSlowVerts,
                 a161Verts ? (100.0 * (double)s.a161DecodeFastVerts / (double)a161Verts) : 0.0,
                 s.catNs[(size_t)GfxDecodeCat::Draw] / 1e6);
        {
            const uint64_t vops = s.a178DlVtxHit + s.a178DlVtxMiss;
            LOG_INFO("A178-{}: opt={} vtxHit={} vtxMiss={} hitPct={:.1f}%",
                     tag ? tag : "stats", GfxNative_DlVtxCacheEnabled() ? 1 : 0, s.a178DlVtxHit,
                     s.a178DlVtxMiss, vops ? (100.0 * (double)s.a178DlVtxHit / (double)vops) : 0.0);
        }
        LOG_INFO("A179-{}: opt={} idxXfIdentSkip={} bpIdentFast={} idxXfFlushSkip={} idxXfFlushCall={} "
                 "bpNop={}",
                 tag ? tag : "stats", GfxNative_IdxXfIdentFlushSkipEnabled() ? 1 : 0,
                 s.a179IdxXfIdentSkip, s.a179BpIdentFast, s.idxXfFlushSkip, s.idxXfFlushCall, s.bpNop);
        {
            const uint64_t iops = s.a181ImmediateHit + s.a181ImmediateMiss;
            LOG_INFO("A181-{}: opt={} immHit={} immMiss={} immPct={:.1f}%",
                     tag ? tag : "stats", GfxNative_ImmediateFlushEnabled() ? 1 : 0, s.a181ImmediateHit,
                     s.a181ImmediateMiss,
                     iops ? (100.0 * (double)s.a181ImmediateHit / (double)iops) : 0.0);
            LOG_INFO("A183-{}: opt={} pipeThinRefresh={}", tag ? tag : "stats",
                     GfxNative_PipeThinRefreshEnabled() ? 1 : 0, s.a183PipeThinRefresh);
            LOG_INFO("A187-{}: opt={} liveDraw={}", tag ? tag : "stats",
                     GfxNative_GxImmediateEnabled() ? 1 : 0, s.a187LiveDraw);
            LOG_INFO("A188-{}: opt={} bpGenSkip={}", tag ? tag : "stats",
                     GfxNative_BpGenSkipEnabled() ? 1 : 0, s.a188BpGenSkip);
            LOG_INFO("A190-{}: a4aDraw={}", tag ? tag : "stats", s.a190A4ADraw);
            LOG_INFO("A191-{}: opt={} efbEmptyFlushSkip={} semanticEarlyOut={}",
                     tag ? tag : "stats", GfxNative_A191Enabled() ? 1 : 0,
                     s.a191EfbEmptyFlushSkip, s.a191SemanticEarlyOut);
            LOG_INFO("A192-{}: dlBpIdentSkip={}", tag ? tag : "stats", s.a192DlBpIdentSkip);
            LOG_INFO("A195-{}: opt={}", tag ? tag : "stats", GfxNative_A195Enabled() ? 1 : 0);
            LOG_INFO("A197-{}: clear={} efb={} xfb={}", tag ? tag : "stats", s.a197DirectClear,
                     s.a197DirectEfb, s.a197DirectXfb);
        }
        {
            const NativeRenderStats& nr = NativeRender_Stats();
            const uint64_t thinOps = nr.thinHit + nr.thinMiss;
            LOG_INFO("A162-{}: opt={} thinHit={} thinMiss={} thinPct={:.1f}% thinSealMs={:.1f} "
                     "thinExecMs={:.1f} submitSealMs={:.1f} assembleMs={:.1f} recordMs={:.1f} "
                     "execMs={:.1f} draws={}",
                     tag ? tag : "stats", GfxNative_ThinFlushEnabled() ? 1 : 0, nr.thinHit, nr.thinMiss,
                     thinOps ? (100.0 * (double)nr.thinHit / (double)thinOps) : 0.0,
                     nr.thinSealNs / 1e6, nr.thinExecNs / 1e6, nr.submitSealNs / 1e6,
                     nr.submitAssembleNs / 1e6, nr.submitRecordNs / 1e6, nr.submitExecNs / 1e6,
                     nr.drawsSubmitted);
            LOG_INFO("A169-{}: opt={} directDraw={} recordMs={:.1f} execMs={:.1f} draws={}",
                     tag ? tag : "stats", NativeRender_DirectDrawPacketEnabled() ? 1 : 0,
                     nr.directDrawPacket, nr.submitRecordNs / 1e6, nr.submitExecNs / 1e6,
                     nr.drawsSubmitted);
            // A182: DX11 budget ledger — est ms/XFB from cumulative / (draws / last draws-per-xfb).
            // A191: A190 A4A bypasses NativeRender drawsSubmitted — use a190A4ADraw.
            const uint32_t dpx = Perf_LastXfbDraws();
            const uint64_t drawsForLedger =
                s.a190A4ADraw ? s.a190A4ADraw : nr.drawsSubmitted;
            const double xfbEst =
                (dpx > 0 && drawsForLedger > 0) ? ((double)drawsForLedger / (double)dpx) : 0.0;
            const double invX = xfbEst > 0.0 ? (1.0 / xfbEst) : 0.0;
            const double flushMs =
                (nr.thinSealNs + nr.thinExecNs + nr.submitSealNs + nr.submitAssembleNs +
                 nr.submitExecNs) /
                1e6;
            const double nestBp = s.catNs[(size_t)GfxDecodeCat::Bp] / 1e6;
            const double nestDl = s.catNs[(size_t)GfxDecodeCat::DlCall] / 1e6;
            const double nestDraw = s.catNs[(size_t)GfxDecodeCat::Draw] / 1e6;
            LOG_INFO("A182-{}: dpx={} draws={} xfbEst={:.0f} thinPct={:.1f}% "
                     "flushPerXfbMs={:.3f} nestBpPerXfbMs={:.3f} nestDlPerXfbMs={:.3f} "
                     "nestDrawPerXfbMs={:.3f} bpOnBpPerXfbMs={:.3f} "
                     "a4aFlushMs=2.1 a4aPresentMs=0.05 a4aMidUnique=60",
                     tag ? tag : "stats", dpx, drawsForLedger, xfbEst,
                     thinOps ? (100.0 * (double)nr.thinHit / (double)thinOps) : 0.0,
                     flushMs * invX, nestBp * invX, nestDl * invX, nestDraw * invX,
                     (s.bpOnBpNs / 1e6) * invX);
        }
        {
            const uint64_t vsOps = s.a165StickyVsSkip + s.a165StickyVsFill;
            LOG_INFO("A165-{}: opt={} vsSkip={} vsFill={} vsSkipPct={:.1f}%",
                     tag ? tag : "stats", GfxNative_StickyVsSkipEnabled() ? 1 : 0, s.a165StickyVsSkip,
                     s.a165StickyVsFill,
                     vsOps ? (100.0 * (double)s.a165StickyVsSkip / (double)vsOps) : 0.0);
            const uint64_t psOps = s.a166StickyPsSkip + s.a166StickyPsFill;
            LOG_INFO("A166-{}: opt={} psSkip={} psFill={} psSkipPct={:.1f}%",
                     tag ? tag : "stats", GfxNative_StickyPsSkipEnabled() ? 1 : 0, s.a166StickyPsSkip,
                     s.a166StickyPsFill,
                     psOps ? (100.0 * (double)s.a166StickyPsSkip / (double)psOps) : 0.0);
        }
    }
    LOG_INFO("A104-{}: xfImmFlushCall={} xfImmFlushSkip={} xfImmInclusiveMs={:.1f}",
             tag ? tag : "stats", s.xfImmFlushCall, s.xfImmFlushSkip,
             s.catNs[(size_t)GfxDecodeCat::XfImm] / 1e6);
    LOG_INFO("A107-{}: xfImmApply={} identical={} changed={} onXfSkip={} identicalPct={:.1f}%",
             tag ? tag : "stats", s.xfImmApply, s.xfImmIdentical, s.xfImmChanged, s.xfImmOnXfSkip,
             (s.xfImmApply) ? (100.0 * (double)s.xfImmIdentical / (double)s.xfImmApply) : 0.0);
    LOG_INFO("A108-{}: fifo={} fifoTop={} fifoDl={} typed={} fused={} forcedWrite={} words={} "
             "beMs={:.1f} identMs={:.1f} writeMs={:.1f} flushMs={:.1f}",
             tag ? tag : "stats", s.xfImmFifo, s.xfImmFifoTop, s.xfImmFifoDl, s.xfImmTyped, s.xfImmFused,
             s.xfImmForcedWrite, s.xfImmWords, s.xfImmBeNs / 1e6, s.xfImmIdentNs / 1e6,
             s.xfImmWriteNs / 1e6, s.xfImmFlushNs / 1e6);
    {
        const NativeRenderStats& nr = NativeRender_Stats();
        const uint64_t xfSealOps = nr.xfSeals + nr.xfSealReuse + nr.xfAlreadySealed;
        LOG_INFO("A109-{}: xfSeals={} xfSealReuse={} xfAlready={} xfPartial={} reusePct={:.1f}% xfSealBytes={} "
                 "submitSealMs={:.1f} assembleMs={:.1f} recordMs={:.1f} execMs={:.1f} draws={}",
                 tag ? tag : "stats", nr.xfSeals, nr.xfSealReuse, nr.xfAlreadySealed, nr.xfSealPartial,
                 xfSealOps ? (100.0 * (double)nr.xfSealReuse / (double)xfSealOps) : 0.0, nr.xfSealBytes,
                 nr.submitSealNs / 1e6, nr.submitAssembleNs / 1e6, nr.submitRecordNs / 1e6,
                 nr.submitExecNs / 1e6, nr.drawsSubmitted);
        const uint64_t matOps = nr.matSeals + nr.matAlreadySealed;
        LOG_INFO("A110-{}: matSeals={} matAlready={} matShare={} matReusePct={:.1f}% paramSeals={} "
                 "sealXfMs={:.1f} sealGeomMs={:.1f} sealMatMs={:.1f} sealPipeMs={:.1f} "
                 "xfMissGen={} xfMissPtr={} xfMissFirst={}",
                 tag ? tag : "stats", nr.matSeals, nr.matAlreadySealed, nr.matSealShared,
                 matOps ? (100.0 * (double)nr.matAlreadySealed / (double)matOps) : 0.0, nr.paramSeals,
                 nr.sealXfNs / 1e6, nr.sealGeomNs / 1e6, nr.sealMatNs / 1e6, nr.sealPipeNs / 1e6,
                 nr.xfSealMissGen, nr.xfSealMissPtr, nr.xfSealMissFirst);
        const uint64_t pipeOps = nr.pipeStickyReuse + nr.pipeStickyMiss;
        LOG_INFO("A111-{}: pipeStickyReuse={} pipeStickyMiss={} stickyPct={:.1f}% pipeSnapGenReuse={} "
                 "fromBatchMs={:.1f} internMs={:.1f} sealPipeMs={:.1f} pipeSeals={} pipeInternHit/miss={}/{}",
                 tag ? tag : "stats", nr.pipeStickyReuse, nr.pipeStickyMiss,
                 pipeOps ? (100.0 * (double)nr.pipeStickyReuse / (double)pipeOps) : 0.0,
                 nr.pipeSnapGenReuse, nr.sealPipeFromBatchNs / 1e6, nr.sealPipeInternNs / 1e6,
                 nr.sealPipeNs / 1e6, nr.pipeSeals, nr.pipeInternHits, nr.pipeInternMisses);
        const uint64_t matMissOps = nr.matSeals;
        LOG_INFO("A112-{}: matIrReuse={} matParamReuse={} irReusePct={:.1f}% paramReusePct={:.1f}% "
                 "paramMs={:.1f} irMs={:.1f} sealMatMs={:.1f} matSeals={} matAlready={} matShare={}",
                 tag ? tag : "stats", nr.matIrReuse, nr.matParamReuse,
                 matMissOps ? (100.0 * (double)nr.matIrReuse / (double)matMissOps) : 0.0,
                 matMissOps ? (100.0 * (double)nr.matParamReuse / (double)matMissOps) : 0.0,
                 nr.sealMatParamNs / 1e6, nr.sealMatIrNs / 1e6, nr.sealMatNs / 1e6, nr.matSeals,
                 nr.matAlreadySealed, nr.matSealShared);
        const uint64_t layOps = nr.asmLayoutReuse + nr.asmLayoutMiss;
        const uint64_t bindOps = nr.asmBindReuse + nr.asmBindMiss;
        const uint64_t rtOps = nr.asmRtReuse + nr.asmRtMiss;
        LOG_INFO("A113-{}: layReuse={} bindReuse={} rtReuse={} layPct={:.1f}% bindPct={:.1f}% rtPct={:.1f}% "
                 "copyMs={:.1f} layMs={:.1f} bindMs={:.1f} rtMs={:.1f} retainMs={:.1f} lastCopyMs={:.1f} "
                 "assembleMs={:.1f}",
                 tag ? tag : "stats", nr.asmLayoutReuse, nr.asmBindReuse, nr.asmRtReuse,
                 layOps ? (100.0 * (double)nr.asmLayoutReuse / (double)layOps) : 0.0,
                 bindOps ? (100.0 * (double)nr.asmBindReuse / (double)bindOps) : 0.0,
                 rtOps ? (100.0 * (double)nr.asmRtReuse / (double)rtOps) : 0.0, nr.asmCopyNs / 1e6,
                 nr.asmLayoutNs / 1e6, nr.asmBindNs / 1e6, nr.asmRtNs / 1e6, nr.asmRetainNs / 1e6,
                 nr.asmLastCopyNs / 1e6, nr.submitAssembleNs / 1e6);
        LOG_INFO("A114-{}: partialApply={} idSticky={} matchMs={:.1f} applyMs={:.1f} idMs={:.1f} "
                 "slotFillMs={:.1f} paramMs={:.1f} irMs={:.1f} sealMatMs={:.1f} matSeals={} matAlready={}",
                 tag ? tag : "stats", nr.matSlotPartialApply, nr.matIdStickyReuse,
                 nr.sealMatMatchNs / 1e6, nr.sealMatApplyNs / 1e6, nr.sealMatIdNs / 1e6,
                 nr.sealMatSlotFillNs / 1e6, nr.sealMatParamNs / 1e6, nr.sealMatIrNs / 1e6,
                 nr.sealMatNs / 1e6, nr.matSeals, nr.matAlreadySealed);
        const uint64_t drawCmdOps = nr.drawCmdStickyReuse + nr.drawCmdSeals;
        LOG_INFO("A115-{}: layReuse={} idxSkip={} cmdSticky={} cmdStickyPct={:.1f}% memsetSkip={} "
                 "sealCmdMs={:.1f} sealTexMs={:.1f} sealGeomMs={:.1f} assembleMs={:.1f} "
                 "submitSealMs={:.1f}",
                 tag ? tag : "stats", nr.geomLayoutReuse, nr.indexValidationSkip, nr.drawCmdStickyReuse,
                 drawCmdOps ? (100.0 * (double)nr.drawCmdStickyReuse / (double)drawCmdOps) : 0.0,
                 nr.asmMemsetSkip, nr.sealCmdNs / 1e6, nr.sealTexNs / 1e6, nr.sealGeomNs / 1e6,
                 nr.submitAssembleNs / 1e6, nr.submitSealNs / 1e6);
        const uint64_t retainOps = nr.asmRetainReuse + nr.asmRetainMiss;
        LOG_INFO("A116-{}: retainReuse={} retainMiss={} retainPct={:.1f}% retainMs={:.1f} "
                 "copyMs={:.1f} assembleMs={:.1f} submitSealMs={:.1f}",
                 tag ? tag : "stats", nr.asmRetainReuse, nr.asmRetainMiss,
                 retainOps ? (100.0 * (double)nr.asmRetainReuse / (double)retainOps) : 0.0,
                 nr.asmRetainNs / 1e6, nr.asmCopyNs / 1e6, nr.submitAssembleNs / 1e6,
                 nr.submitSealNs / 1e6);
        const uint64_t copySkipOps = nr.asmTexCopySkip + nr.asmParamsCopySkip + nr.asmKeysCopySkip;
        LOG_INFO("A117-{}: texSkip={} paramsSkip={} keysSkip={} retainInPlace={} "
                 "copyTexMs={:.1f} copyParamsMs={:.1f} copyKeysMs={:.1f} copyMs={:.1f} "
                 "retainMs={:.1f} assembleMs={:.1f}",
                 tag ? tag : "stats", nr.asmTexCopySkip, nr.asmParamsCopySkip, nr.asmKeysCopySkip,
                 nr.asmRetainInPlace, nr.asmCopyTexNs / 1e6, nr.asmCopyParamsNs / 1e6,
                 nr.asmCopyKeysNs / 1e6, nr.asmCopyNs / 1e6, nr.asmRetainNs / 1e6,
                 nr.submitAssembleNs / 1e6);
        (void)copySkipOps;
        const uint64_t matOps118 = nr.matAlreadySealed + nr.matSeals;
        LOG_INFO("A118-{}: matAlready={} matSeals={} matReusePct={:.1f}% missVsPs={} missSnap={} "
                 "missRaster={} missOther={} bulkParam={} lastFirst={} paramSkip={} "
                 "matchMs={:.1f} paramMs={:.1f} idMs={:.1f} slotFillMs={:.1f} applyMs={:.1f} "
                 "irMs={:.1f} sealMatMs={:.1f} submitSealMs={:.1f}",
                 tag ? tag : "stats", nr.matAlreadySealed, nr.matSeals,
                 matOps118 ? (100.0 * (double)nr.matAlreadySealed / (double)matOps118) : 0.0,
                 nr.matMissVsPs, nr.matMissSnap, nr.matMissRaster, nr.matMissOther,
                 nr.matParamBulkCopy, nr.matMatchLastFirst, nr.matParamReuseSkip,
                 nr.sealMatMatchNs / 1e6, nr.sealMatParamNs / 1e6, nr.sealMatIdNs / 1e6,
                 nr.sealMatSlotFillNs / 1e6, nr.sealMatApplyNs / 1e6, nr.sealMatIrNs / 1e6,
                 nr.sealMatNs / 1e6, nr.submitSealNs / 1e6);
    }
    LOG_INFO("A5k-{}: flushIdx={} flushOther={} empty={} nonEmpty={} batches={} verts={} idx={} "
             "maxV={} maxI={} texDecMs={:.1f} texSkip={} texMaps={} prepMs={:.1f} submitMs={:.1f} "
             "bodyMs={:.1f} vk={} d3d={}",
             tag ? tag : "stats", s.flushIdxOrigin, s.flushOtherOrigin, s.flushEmpty, s.flushNonEmpty,
             s.flushBatches, s.flushVerts, s.flushIndices, s.flushMaxVerts, s.flushMaxIndices,
             s.flushTexDecodeNs / 1e6, s.flushTexDecodeSkip, s.flushTexDecodeMaps, s.flushPrepNs / 1e6,
             s.flushSubmitNs / 1e6, s.flushBodyNs / 1e6, s.flushVk, s.flushD3d);
    struct OpRow
    {
        uint32_t op = 0;
        uint64_t count = 0;
        uint64_t inclNs = 0;
        uint64_t exclNs = 0;
    };
    OpRow top[12]{};
    int ntop = 0;
    for (uint32_t op = 0; op < 256; op++)
    {
        if (!s.opcodeCount[op]) continue;
        int slot = ntop < 12 ? ntop++ : -1;
        if (slot < 0)
        {
            int worst = 0;
            for (int i = 1; i < 12; i++)
                if (top[i].inclNs < top[worst].inclNs) worst = i;
            if (s.opcodeInclNs[op] <= top[worst].inclNs) continue;
            slot = worst;
        }
        top[slot] = { op, s.opcodeCount[op], s.opcodeInclNs[op], s.opcodeExclNs[op] };
    }
    for (int i = 0; i < ntop; i++)
        for (int j = i + 1; j < ntop; j++)
            if (top[j].inclNs > top[i].inclNs)
            {
                OpRow t = top[i];
                top[i] = top[j];
                top[j] = t;
            }
    for (int i = 0; i < ntop; i++)
    {
        const double avgUs = top[i].count ? (double)top[i].inclNs / (double)top[i].count / 1e3 : 0.0;
        LOG_INFO("A104-{}: opcode={:02x} count={} inclMs={:.1f} exclMs={:.1f} avgUs={:.3f}",
                 tag ? tag : "stats", top[i].op, top[i].count, top[i].inclNs / 1e6, top[i].exclNs / 1e6, avgUs);
    }
    GxShadow_LogProfile(tag);
    GxDefer_LogStats(tag);
    Render_LogMatSnapStats(tag);
    Render_LogA104CopyStats(tag);
    NativeBP::LogProfile(tag);
}

bool GfxNative_EnqueueXfImm(uint32_t addr, uint32_t count, const uint32_t* words, bool wordsAreBE)
{
    if (!words || count == 0 || count > kXfWordsMax) return false;
    uint32_t host[kXfWordsMax];
    if (wordsAreBE)
        for (uint32_t i = 0; i < count; i++) host[i] = __builtin_bswap32(words[i]);
    else
        std::memcpy(host, words, count * sizeof(uint32_t));
    return EnqueueXf(addr, count, host);
}

bool GfxNative_EnqueueBp(uint32_t word) { return EnqueueBpWord(word); }

bool GfxNative_PeekTypedAfterFifoW(size_t& outAfterFifoW)
{
    const uint32_t r = s_typedR.load(std::memory_order_relaxed);
    const uint32_t w = s_typedW.load(std::memory_order_acquire);
    if (r == w) return false;
    outAfterFifoW = s_typed[r % kTypedCap].afterFifoW;
    return true;
}

void GfxNative_DrainReady(size_t fifoBytesDecoded)
{
    for (;;)
    {
        uint32_t r = s_typedR.load(std::memory_order_relaxed);
        uint32_t w = s_typedW.load(std::memory_order_acquire);
        if (r == w) return;
        const TypedCmd& c = s_typed[r % kTypedCap];
        if (c.afterFifoW > fifoBytesDecoded) return;
        if (c.kind == TypedKind::Bp) ApplyBp(c);
        else if (c.kind == TypedKind::XfIdx) ApplyXfIdx(c);
        else ApplyXf(c);
        s_typedR.store(r + 1, std::memory_order_release);
    }
}

void GfxNative_NoteGather(uint64_t bytes, uint64_t ns)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.fifoBytesIn += bytes;
    s_stats.gatherNs += ns;
}

void GfxNative_NoteDecode(uint64_t bytes, uint64_t cmds, uint64_t ns, bool topLevel)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.cmdsDecoded += cmds;
    if (topLevel)
    {
        s_stats.fifoBytesDecoded += bytes;
        s_stats.decodeNs += ns;
    }
    else
    {
        s_stats.dlBytesDecoded += bytes;
        s_stats.decodeNestedNs += ns;
    }
}

void GfxNative_NoteOpcode(uint8_t op, uint64_t count)
{
    if (!GfxNative_ProfEnabled()) return;
    // Hot path: atomics (same as idx Notes) — avoids per-op mutex in FIFO decode.
    AtomicAddU64(s_stats.opcodeCount[op], count);
    if (op == 0x08) AtomicAddU64(s_stats.cpLoads, count);
    else if (op == 0x10) AtomicAddU64(s_stats.xfLoads, count);
    else if (op == 0x61) AtomicAddU64(s_stats.bpLoads, count);
    else if (op == 0x40) AtomicAddU64(s_stats.dlCalls, count);
    else if (op & 0x80) AtomicAddU64(s_stats.drawOps, count);
    else if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) AtomicAddU64(s_stats.xfLoads, count);
}

void GfxNative_NoteOpcodeTiming(uint8_t op, uint64_t count, uint64_t inclusiveNs, uint64_t exclusiveNs)
{
    if (!GfxNative_ProfEnabled()) return;
    GfxNative_NoteOpcode(op, count);
    AtomicAddU64(s_stats.opcodeInclNs[op], inclusiveNs);
    AtomicAddU64(s_stats.opcodeExclNs[op], exclusiveNs);
}

void GfxNative_NoteOpcodeTimingMix(uint64_t op20, uint64_t op28, uint64_t op30, uint64_t op38,
                                   uint64_t inclusiveNs, uint64_t exclusiveNs)
{
    if (!GfxNative_ProfEnabled()) return;
    const uint64_t total = op20 + op28 + op30 + op38;
    if (!total) return;
    struct Piece
    {
        uint8_t op;
        uint64_t count;
    } pieces[] = { { 0x20, op20 }, { 0x28, op28 }, { 0x30, op30 }, { 0x38, op38 } };
    uint64_t inclUsed = 0, exclUsed = 0, seen = 0;
    for (const Piece& p : pieces)
    {
        if (!p.count) continue;
        seen += p.count;
        const bool last = seen == total;
        const uint64_t incl = last ? (inclusiveNs - inclUsed) : (inclusiveNs * p.count) / total;
        const uint64_t excl = last ? (exclusiveNs - exclUsed) : (exclusiveNs * p.count) / total;
        inclUsed += incl;
        exclUsed += excl;
        GfxNative_NoteOpcodeTiming(p.op, p.count, incl, excl);
    }
}

void GfxNative_NoteDecodeCat(GfxDecodeCat cat, uint64_t ns)
{
    if (!GfxNative_DecodeProfEnabled()) return;
    const size_t i = (size_t)cat;
    if (i >= (size_t)GfxDecodeCat::Count) return;
    std::lock_guard lk(s_statsMu);
    s_stats.catNs[i] += ns;
    s_stats.catCount[i]++;
}

void GfxNative_NoteBpNop()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.bpNop++;
}

void GfxNative_NoteXfImmFlush(bool skipped)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    if (skipped)
        s_stats.xfImmFlushSkip++;
    else
        s_stats.xfImmFlushCall++;
}

void GfxNative_NoteBpOnBpSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.bpOnBpSkip++;
}

void GfxNative_NoteBpOnBpCall()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.bpOnBpCall++;
}

void GfxNative_NoteTevIdentNop()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.tevIdentNop++;
}

void GfxNative_NoteA137TevColorSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a137TevColorSkip++;
}

void GfxNative_NoteA137TevKonstInline()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a137TevKonstInline++;
}

void GfxNative_NoteA140InputSnapHit()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a140InputSnapHit++;
}

void GfxNative_NoteA140InputSnapMiss()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a140InputSnapMiss++;
}

void GfxNative_NoteA140FlushPrepHit()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a140FlushPrepHit++;
}

void GfxNative_NoteA140FlushPrepMiss()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a140FlushPrepMiss++;
}

void GfxNative_NoteA160FlushPrepFull()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a160FlushPrepFull++;
}

void GfxNative_NoteA160FlushPrepTexPartial()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a160FlushPrepTexPartial++;
}

void GfxNative_NoteA160FlushPrepMiss()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a160FlushPrepMiss++;
}

void GfxNative_NoteA161DecodeFast(uint32_t vertCount)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a161DecodeFastDraws++;
    s_stats.a161DecodeFastVerts += vertCount;
}

void GfxNative_NoteA161DecodeSlow(uint32_t vertCount)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a161DecodeSlowDraws++;
    s_stats.a161DecodeSlowVerts += vertCount;
}

void GfxNative_NoteA165StickyVsSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a165StickyVsSkip++;
}

void GfxNative_NoteA165StickyVsFill()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a165StickyVsFill++;
}

void GfxNative_NoteA166StickyPsSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a166StickyPsSkip++;
}

void GfxNative_NoteA166StickyPsFill()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a166StickyPsFill++;
}

void GfxNative_NoteA178DlVtxHit()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a178DlVtxHit++;
}

void GfxNative_NoteA178DlVtxMiss()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a178DlVtxMiss++;
}

void GfxNative_NoteA179IdxXfIdentSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a179IdxXfIdentSkip++;
}

void GfxNative_NoteA179BpIdentFast()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a179BpIdentFast++;
}

void GfxNative_NoteA181ImmediateHit()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a181ImmediateHit++;
}

void GfxNative_NoteA181ImmediateMiss()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a181ImmediateMiss++;
}

void GfxNative_NoteA183PipeThinRefresh()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a183PipeThinRefresh++;
}

void GfxNative_NoteA187LiveDraw()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a187LiveDraw++;
}

void GfxNative_NoteA190A4ADraw()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a190A4ADraw++;
}

void GfxNative_NoteA188BpGenSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a188BpGenSkip++;
}

bool GfxNative_A191Enabled()
{
    if (s_a191Opt < 0)
    {
        const char* e = std::getenv("SCR_A191_NEST_BP");
        s_a191Opt = (e && e[0] == '0') ? 0 : 1;
        if (s_a191Opt)
        {
            LOG_INFO("A191: NEST_BP=1 (default) — empty EFB Flush skip + A140 gens (A188 off) "
                     "(set SCR_A191_NEST_BP=0 to disable)");
            LOG_INFO("A199: DX11-era ApplyBp port — inline store + lazy NativeBP semantics (pre-A7v)");
        }
    }
    return s_a191Opt != 0;
}

void GfxNative_NoteA191EfbEmptyFlushSkip()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a191EfbEmptyFlushSkip++;
}

void GfxNative_NoteA191SemanticEarlyOut()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a191SemanticEarlyOut++;
}

void GfxNative_NoteA192DlBpIdentSkip(uint64_t words)
{
    if (!GfxNative_ProfEnabled() || !words) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a192DlBpIdentSkip += words;
}

bool GfxNative_A195Enabled()
{
    if (s_a195Opt < 0)
    {
        const char* e = std::getenv("SCR_A195_DX11_LEFTOVER");
        s_a195Opt = (e && e[0] == '0') ? 0 : 1;
        if (s_a195Opt)
            LOG_INFO("A195: DX11_LEFTOVER=1 (default) — A140 no xfRegGen gate (DX11 sticky shape) "
                     "(set SCR_A195_DX11_LEFTOVER=0 to disable)");
    }
    return s_a195Opt != 0;
}

void GfxNative_NoteA195EfbDirect()
{
    GfxNative_NoteA197DirectEfb();
}

static void NoteA197Once()
{
    static std::atomic<int> s_logged{0};
    if (s_logged.exchange(1) == 0)
        LOG_INFO("A197: DX11-shaped Clear/EFB/XFB — VkGx_* direct (no Seal/Record/FrameCommand)");
}

static void NoteA199Once()
{
    static std::atomic<int> s_logged{0};
    if (s_logged.exchange(1) == 0)
        LOG_INFO("A199: DX11-era ApplyBp port — inline store + lazy NativeBP semantics (pre-A7v)");
}

void GfxNative_NoteA199Dx11Apply()
{
    NoteA199Once();
}

void GfxNative_NoteA197DirectClear()
{
    NoteA197Once();
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a197DirectClear++;
}

void GfxNative_NoteA197DirectEfb()
{
    NoteA197Once();
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a197DirectEfb++;
    s_stats.a195EfbDirect++;
}

void GfxNative_NoteA197DirectXfb()
{
    NoteA197Once();
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a197DirectXfb++;
}

void GfxNative_NoteBpEmptyFlush(bool skipped)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    if (skipped)
        s_stats.bpEmptyFlushSkip++;
    else
        s_stats.bpEmptyFlushCall++;
}

void GfxNative_NoteA173BpBurst(uint64_t cmds, uint64_t pendingAtStart, uint64_t flushes)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a173BpBurstRuns++;
    s_stats.a173BpBurstCmds += cmds;
    s_stats.a173BpBurstPending += pendingAtStart;
    s_stats.a173BpBurstFlushes += flushes;
}

void GfxNative_NoteA173SyncGpuHit()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a173SyncGpuHit++;
}

void GfxNative_NoteA173SyncGpuMiss()
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.a173SyncGpuMiss++;
}

void GfxNative_NoteXfImmApply(bool identical, bool skippedOnXf)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    s_stats.xfImmApply++;
    if (identical) s_stats.xfImmIdentical++;
    else s_stats.xfImmChanged++;
    if (skippedOnXf) s_stats.xfImmOnXfSkip++;
}

void GfxNative_NoteXfImmOrigin(bool fromFifo, bool inDisplayList, bool fused, bool forcedWrite)
{
    if (!GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_statsMu);
    if (fromFifo)
    {
        s_stats.xfImmFifo++;
        if (inDisplayList) s_stats.xfImmFifoDl++;
        else s_stats.xfImmFifoTop++;
    }
    else
        s_stats.xfImmTyped++;
    if (fused) s_stats.xfImmFused++;
    if (forcedWrite) s_stats.xfImmForcedWrite++;
}

void GfxNative_NoteXfImmStage(uint64_t beNs, uint64_t identNs, uint64_t writeNs, uint64_t words,
                              uint64_t flushNs)
{
    if (!GfxNative_ProfEnabled()) return;
    AtomicAddU64(s_stats.xfImmBeNs, beNs);
    AtomicAddU64(s_stats.xfImmIdentNs, identNs);
    AtomicAddU64(s_stats.xfImmWriteNs, writeNs);
    AtomicAddU64(s_stats.xfImmFlushNs, flushNs);
    AtomicAddU64(s_stats.xfImmWords, words);
}

void GfxNative_NoteBpDispatch(uint64_t dispatchExclusiveNs, uint64_t cmds)
{
    if (!GfxNative_ProfEnabled()) return;
    AtomicAddU64(s_stats.bpDispatchNs, dispatchExclusiveNs);
    AtomicAddU64(s_stats.bpDispatchCmds, cmds);
}

void GfxNative_NoteBpHandler(uint64_t handlerNs, uint64_t flushNs, uint64_t onBpNs)
{
    if (!GfxNative_ProfEnabled()) return;
    AtomicAddU64(s_stats.bpHandlerNs, handlerNs);
    AtomicAddU64(s_stats.bpFlushNs, flushNs);
    AtomicAddU64(s_stats.bpOnBpNs, onBpNs);
}

void GfxNative_NoteIndexedXfFifo(uint8_t op, bool inDisplayList)
{
    if (!GfxNative_ProfEnabled()) return;
    const uint64_t t0 = GfxNative_IndexedXfDispatchOptEnabled() ? Platform_PerfCounter() : 0;
    if (op == 0x20) AtomicAddU64(s_stats.fifoIdxOp20, 1);
    else if (op == 0x28) AtomicAddU64(s_stats.fifoIdxOp28, 1);
    else if (op == 0x30) AtomicAddU64(s_stats.fifoIdxOp30, 1);
    else if (op == 0x38) AtomicAddU64(s_stats.fifoIdxOp38, 1);
    if (inDisplayList) AtomicAddU64(s_stats.fifoIdxDl, 1);
    else AtomicAddU64(s_stats.fifoIdxTop, 1);
    if (t0)
    {
        const uint64_t freq = Platform_PerfFrequency();
        if (freq) AtomicAddU64(s_stats.idxXfNoteNs, (Platform_PerfCounter() - t0) * 1000000000ull / freq);
    }
}

void GfxNative_NoteIndexedXfFlush(bool skipped)
{
    if (!GfxNative_ProfEnabled()) return;
    if (skipped) AtomicAddU64(s_stats.idxXfFlushSkip, 1);
    else AtomicAddU64(s_stats.idxXfFlushCall, 1);
}

void GfxNative_NoteIndexedXfApply(uint32_t guestBytes, bool identical, bool calledOnXf, uint64_t guestNs,
                                  uint64_t onXfNs, uint64_t applyNs, uint64_t flushNs)
{
    if (!GfxNative_ProfEnabled()) return;
    AtomicAddU64(s_stats.idxXfApply, 1);
    AtomicAddU64(s_stats.idxXfGuestBytes, guestBytes);
    if (identical) AtomicAddU64(s_stats.idxXfIdentical, 1);
    else AtomicAddU64(s_stats.idxXfChanged, 1);
    (void)calledOnXf;
    AtomicAddU64(s_stats.idxXfGuestNs, guestNs);
    AtomicAddU64(s_stats.idxXfOnXfNs, onXfNs);
    AtomicAddU64(s_stats.idxXfApplyNs, applyNs);
    AtomicAddU64(s_stats.idxXfFlushNs, flushNs);
}

void GfxNative_NoteIndexedXfCompatApply()
{
    AtomicAddU64(s_stats.idxXfCompatApply, 1);
}

void GfxNative_NoteIndexedXfNativeApply(int array, uint64_t resolveNs, uint64_t prepNs)
{
    AtomicAddU64(s_stats.idxXfNativeApply, 1);
    if (array == 14) AtomicAddU64(s_stats.idxXfNativeTex, 1);
    else if (array == 15) AtomicAddU64(s_stats.idxXfNativeLight, 1);
    // Timing only when profiling; prepNs is a small MonoNs delta (never wrap-add).
    if (GfxNative_ProfEnabled() && prepNs < 100000000ull)
        AtomicAddU64(s_stats.idxXfNativePrepNs, prepNs);
    (void)resolveNs;
}

void GfxNative_NoteIndexedXfFifoBatch(uint64_t op20, uint64_t op28, uint64_t op30, uint64_t op38,
                                      bool inDisplayList, uint64_t cmdCount)
{
    if (!GfxNative_ProfEnabled() || cmdCount == 0) return;
    const uint64_t t0 = Platform_PerfCounter();
    AtomicAddU64(s_stats.fifoIdxOp20, op20);
    AtomicAddU64(s_stats.fifoIdxOp28, op28);
    AtomicAddU64(s_stats.fifoIdxOp30, op30);
    AtomicAddU64(s_stats.fifoIdxOp38, op38);
    if (inDisplayList) AtomicAddU64(s_stats.fifoIdxDl, cmdCount);
    else AtomicAddU64(s_stats.fifoIdxTop, cmdCount);
    AtomicAddU64(s_stats.xfLoads, cmdCount);
    const uint64_t freq = Platform_PerfFrequency();
    if (freq)
        AtomicAddU64(s_stats.idxXfNoteNs, (Platform_PerfCounter() - t0) * 1000000000ull / freq);
}

void GfxNative_NoteIndexedXfDispatch(uint64_t dispatchExclusiveNs, uint64_t cmds, uint64_t noteNs)
{
    if (!GfxNative_ProfEnabled()) return;
    AtomicAddU64(s_stats.idxXfDispatchNs, dispatchExclusiveNs);
    AtomicAddU64(s_stats.idxXfDispatchRuns, 1);
    AtomicAddU64(s_stats.idxXfDispatchCmds, cmds);
    AtomicAddU64(s_stats.idxXfNoteNs, noteNs);
}

void GfxNative_NoteFlushBegin(bool fromIndexedXf, bool empty, uint32_t vertCount, uint32_t indexCount)
{
    if (!GfxNative_ProfEnabled()) return;
    if (fromIndexedXf) AtomicAddU64(s_stats.flushIdxOrigin, 1);
    else AtomicAddU64(s_stats.flushOtherOrigin, 1);
    if (empty)
    {
        AtomicAddU64(s_stats.flushEmpty, 1);
        return;
    }
    AtomicAddU64(s_stats.flushNonEmpty, 1);
    AtomicAddU64(s_stats.flushBatches, 1);
    AtomicAddU64(s_stats.flushVerts, vertCount);
    AtomicAddU64(s_stats.flushIndices, indexCount);
    // Relaxed max: may tear under concurrent LogStats; exclusive timing remains valid.
    uint64_t curV = s_stats.flushMaxVerts;
    while (vertCount > curV &&
           !__atomic_compare_exchange_n(&s_stats.flushMaxVerts, &curV, (uint64_t)vertCount, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED))
    {
    }
    uint64_t curI = s_stats.flushMaxIndices;
    while (indexCount > curI &&
           !__atomic_compare_exchange_n(&s_stats.flushMaxIndices, &curI, (uint64_t)indexCount, false,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED))
    {
    }
}

void GfxNative_NoteFlushDetail(uint64_t bodyNs, uint64_t texDecodeNs, uint64_t prepNs, uint64_t submitNs,
                               uint64_t texDecodeSkip, uint64_t texDecodeMaps, bool vulkan)
{
    if (!GfxNative_ProfEnabled()) return;
    AtomicAddU64(s_stats.flushBodyNs, bodyNs);
    AtomicAddU64(s_stats.flushTexDecodeNs, texDecodeNs);
    AtomicAddU64(s_stats.flushPrepNs, prepNs);
    AtomicAddU64(s_stats.flushSubmitNs, submitNs);
    AtomicAddU64(s_stats.flushTexDecodeSkip, texDecodeSkip);
    AtomicAddU64(s_stats.flushTexDecodeMaps, texDecodeMaps);
    if (vulkan) AtomicAddU64(s_stats.flushVk, 1);
    else AtomicAddU64(s_stats.flushD3d, 1);
}

// ---- PPC overrides (XF A5a/A5b) ----

enum class XfKind : uint8_t { Pos, Nrm, Tex };

static void DirectOrOriginalXf(PPCContext& ctx, uint8_t* base, uint32_t xfAddr, uint32_t count, GA orig, XfKind kind)
{
    EnsureFlags();
    if (!s_direct || GX_FifoRecordingToRAM())
    {
        if (s_direct && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return;
    }
    const uint32_t mtxEa = ctx.r[3];
    uint32_t words[kXfWordsMax];
    for (uint32_t i = 0; i < count; i++)
        words[i] = GuestU32(mtxEa + 4 * i);
    if (!EnqueueXf(xfAddr, count, words))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return;
    }
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        if (kind == XfKind::Pos) s_stats.directPos++;
        else if (kind == XfKind::Nrm) s_stats.directNrm++;
        else s_stats.directTex++;
    }
}

PPC_OVERRIDE(GXLoadPosMtxImm)
{
    const uint32_t id = ctx.r[4] & 63u;
    DirectOrOriginalXf(ctx, base, id * 4u, 12u, GA::GXLoadPosMtxImm, XfKind::Pos);
}

PPC_OVERRIDE(GXLoadNrmMtxImm)
{
    // 32 normal matrices. The shader reads (positionIndex & 31), so an id of
    // 60 (GX_IDENTITY) has to land in slot 28, not at row 180.
    const uint32_t id = ctx.r[4] & 31u;
    DirectOrOriginalXf(ctx, base, 0x400u + id * 3u, 9u, GA::GXLoadNrmMtxImm, XfKind::Nrm);
}

PPC_OVERRIDE(GXLoadTexMtxImm)
{
    // void GXLoadTexMtxImm(f32 mtx[][4], u32 id, GXTexMtxType type); SNCP8P @ 8036EF50.
    const uint32_t id = ctx.r[4];
    const uint32_t type = ctx.r[5];
    const uint32_t addr = (id >= 0x40u) ? ((id - 0x40u) * 4u + 0x500u) : (id * 4u);
    const uint32_t count = (type == 1u) ? 8u : 12u;
    DirectOrOriginalXf(ctx, base, addr, count, GA::GXLoadTexMtxImm, XfKind::Tex);
}

// ---- A5g indexed XF (SNCP8P PosMtxIndx@8036EE60 / NrmMtxIndx3x3@8036EEF0) ----

static void DirectOrOriginalXfIdx(PPCContext& ctx, uint8_t* base, int array, uint32_t index, uint32_t size,
                                  uint32_t xfAddr, GA orig, bool isPos)
{
    EnsureFlags();
    if (!s_directIdxXf || GX_FifoRecordingToRAM())
    {
        if (s_directIdxXf && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return;
    }
    if (!EnqueueXfIdx(array, index, size, xfAddr))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return;
    }
    // Bank counters (idxPos/idxNrm) are recorded inside GfxNative_EnqueueIndexedXfCmd.
    (void)isPos;
}

PPC_OVERRIDE(GXLoadPosMtxIndx)
{
    // void GXLoadPosMtxIndx(u16 index, u32 id); SNCP8P @ 8036EE60 → FIFO 0x20, size 12, CP array 12.
    const uint32_t index = ctx.r[3] & 0xFFFFu;
    const uint32_t id = ctx.r[4] & 63u;
    DirectOrOriginalXfIdx(ctx, base, 12, index, 12u, id * 4u, GA::GXLoadPosMtxIndx, true);
}

PPC_OVERRIDE(GXLoadNrmMtxIndx3x3)
{
    // void GXLoadNrmMtxIndx3x3(u16 index, u32 id); SNCP8P @ 8036EEF0 → FIFO 0x28, size 9, CP array 13.
    const uint32_t index = ctx.r[3] & 0xFFFFu;
    const uint32_t id = ctx.r[4] & 31u;
    const uint32_t xfAddr = 0x400u + id * 3u;
    DirectOrOriginalXfIdx(ctx, base, 13, index, 9u, xfAddr, GA::GXLoadNrmMtxIndx3x3, false);
}

// ---- PPC overrides (BP A5c) — SNCP8P addresses verified against DOL / recomp ----

PPC_OVERRIDE(GXSetTevColorIn)
{
    // void GXSetTevColorIn(GXTevStageID stage, a,b,c,d); @ 8036D500
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetTevColorIn);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t stageOff = (ctx.r[3] << 2) & 0xFFFFFFFCu;
    const uint32_t ea = gx + stageOff + kGxTevColorEnvOff;
    uint32_t word = GuestU32(ea);
    word = (Rotl(ctx.r[4], 12) & 0xF000) | (word & 0xFFFF0FFF);
    word = (Rotl(ctx.r[5], 8) & 0xF00) | (word & 0xFFFFF0FF);
    word = (Rotl(ctx.r[6], 4) & 0xF0) | (word & 0xFFFFFF0F);
    word = (ctx.r[7] & 0xF) | (word & 0xFFFFFFF0);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetTevColorIn, BpKind::Tev)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetTevAlphaIn)
{
    // @ 8036D540
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetTevAlphaIn);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t stageOff = (ctx.r[3] << 2) & 0xFFFFFFFCu;
    const uint32_t ea = gx + stageOff + kGxTevAlphaEnvOff;
    uint32_t word = GuestU32(ea);
    word = (Rotl(ctx.r[4], 13) & 0xE000) | (word & 0xFFFF1FFF);
    word = (Rotl(ctx.r[5], 10) & 0x1C00) | (word & 0xFFFFE3FF);
    word = (Rotl(ctx.r[6], 7) & 0x380) | (word & 0xFFFFFC7F);
    word = (Rotl(ctx.r[7], 4) & 0x70) | (word & 0xFFFFFF8F);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetTevAlphaIn, BpKind::Tev)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetTevColorOp)
{
    // @ 8036D580 — matches recomp branch on op<=1 vs else
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetTevColorOp);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t stageOff = (ctx.r[3] << 2) & 0xFFFFFFFCu;
    const uint32_t ea = gx + stageOff + kGxTevColorEnvOff;
    uint32_t word = GuestU32(ea);
    const uint32_t op = ctx.r[4];
    word = (Rotl(op, 18) & 0x40000) | (word & 0xFFFBFFFF);
    if ((int32_t)op <= 1)
    {
        word = (Rotl(ctx.r[6], 20) & 0x300000) | (word & 0xFFCFFFFF);
        word = (Rotl(ctx.r[5], 16) & 0x30000) | (word & 0xFFFCFFFF);
    }
    else
    {
        word = (Rotl(op, 19) & 0x300000) | (word & 0xFFCFFFFF);
        word = word | 0x30000;
    }
    word = (Rotl(ctx.r[7], 19) & 0x80000) | (word & 0xFFF7FFFF);
    word = (Rotl(ctx.r[8], 22) & 0xC00000) | (word & 0xFF3FFFFF);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetTevColorOp, BpKind::Tev)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetTevAlphaOp)
{
    // @ 8036D5E0 — mirror of ColorOp against alpha env
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetTevAlphaOp);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t stageOff = (ctx.r[3] << 2) & 0xFFFFFFFCu;
    const uint32_t ea = gx + stageOff + kGxTevAlphaEnvOff;
    uint32_t word = GuestU32(ea);
    const uint32_t op = ctx.r[4];
    word = (Rotl(op, 18) & 0x40000) | (word & 0xFFFBFFFF);
    if ((int32_t)op <= 1)
    {
        word = (Rotl(ctx.r[6], 20) & 0x300000) | (word & 0xFFCFFFFF);
        word = (Rotl(ctx.r[5], 16) & 0x30000) | (word & 0xFFFCFFFF);
    }
    else
    {
        word = (Rotl(op, 19) & 0x300000) | (word & 0xFFCFFFFF);
        word = word | 0x30000;
    }
    word = (Rotl(ctx.r[7], 19) & 0x80000) | (word & 0xFFF7FFFF);
    word = (Rotl(ctx.r[8], 22) & 0xC00000) | (word & 0xFF3FFFFF);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetTevAlphaOp, BpKind::Tev)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetBlendMode)
{
    // void GXSetBlendMode(GXBlendMode type, src, dst, logic); @ 8036DFD0
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetBlendMode);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t ea = gx + kGxCmode0Off;
    uint32_t word = GuestU32(ea);
    const uint32_t type = ctx.r[3];
    const uint32_t tM3 = type + 0xFFFFFFFDu; // type - 3
    const uint32_t tM2 = type + 0xFFFFFFFEu; // type - 2
    word = (Rotl(Cntlzw(tM3), 6) & 0x800) | (word & 0xFFFFF7FF);
    word = (type & 0x1) | (word & 0xFFFFFFFE);
    word = (Rotl(Cntlzw(tM2), 28) & 0x2) | (word & 0xFFFFFFFD);
    word = (Rotl(ctx.r[6], 12) & 0xF000) | (word & 0xFFFF0FFF);
    word = (Rotl(ctx.r[4], 8) & 0x700) | (word & 0xFFFFF8FF);
    word = (Rotl(ctx.r[5], 5) & 0xE0) | (word & 0xFFFFFF1F);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetBlendMode, BpKind::Blend)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetColorUpdate)
{
    // @ 8036E020
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetColorUpdate);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t ea = gx + kGxCmode0Off;
    uint32_t word = GuestU32(ea);
    word = (Rotl(ctx.r[3], 3) & 0x8) | (word & 0xFFFFFFF7);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetColorUpdate, BpKind::PeBit)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetAlphaUpdate)
{
    // @ 8036E050
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetAlphaUpdate);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t ea = gx + kGxCmode0Off;
    uint32_t word = GuestU32(ea);
    word = (Rotl(ctx.r[3], 4) & 0x10) | (word & 0xFFFFFFEF);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetAlphaUpdate, BpKind::PeBit)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

PPC_OVERRIDE(GXSetZMode)
{
    // void GXSetZMode(GXBool compare_enable, GXCompare func, GXBool update_enable); @ 8036E080
    EnsureFlags();
    if (!s_directBp || GX_FifoRecordingToRAM())
    {
        if (s_directBp && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        PPC_ORIGINAL(GXSetZMode);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t ea = gx + kGxZmodeOff;
    uint32_t word = GuestU32(ea);
    word = (ctx.r[3] & 0x1) | (word & 0xFFFFFFFE);
    word = (Rotl(ctx.r[4], 1) & 0xE) | (word & 0xFFFFFFF1);
    word = (Rotl(ctx.r[5], 4) & 0x10) | (word & 0xFFFFFFEF);
    if (!DirectOrOriginalBp(ctx, base, word, GA::GXSetZMode, BpKind::Z)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
}

// ---- A5d hot BP / KSEL ----

static bool HotOrOriginal(PPCContext& ctx, uint8_t* base, bool enabled, GA orig)
{
    EnsureFlags();
    if (!enabled || GX_FifoRecordingToRAM())
    {
        if (enabled && GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
            if (GX_FifoRecordingToRAM()) s_stats.directDlRecord++;
        }
        g_ppcOriginals[(uint32_t)orig](ctx, base);
        return false;
    }
    return true;
}

static bool EnqueueBpOrFallback(PPCContext& ctx, uint8_t* base, uint32_t word, GA orig)
{
    if (EnqueueBpWord(word)) return true;
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directFallback++;
    }
    g_ppcOriginals[(uint32_t)orig](ctx, base);
    return false;
}

// A105: IND_IMASK flush-skip is only valid when the shadow is populated AND the guest
// __gx word already matches NativeBP. Pre-A105 skipped on IsValid alone, so a guest
// memory update that had not yet been committed via BP could ClearDirty and leave
// NativeBP/hardware with a stale mask — breaking indirect TEV (Tropical Resort cyan wash).
static bool IndImaskFlushCanSkip(uint32_t guestWord)
{
    EnsureFlags();
    if (s_imaskFlushSkip == 0) return false;
    if (!GxShadow_IsValid(0x0F)) return false;
    return NativeBP::Reg(0x0F) == (guestWord & 0xFFFFFFu);
}

PPC_OVERRIDE(GXFlushTextureState)
{
    // __GXFlushTextureState @ 8036D430 — re-emits IND_IMASK (BP 0x0F) from gx+0x174.
    if (!HotOrOriginal(ctx, base, s_directHot != 0, GA::GXFlushTextureState)) return;
    const uint32_t gx = GxDataEa();
    const uint32_t word = GuestU32(gx + kGxIndImaskOff);
    if (IndImaskFlushCanSkip(word))
    {
        ClearDirty(gx);
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directBpFlushSkip++;
            s_stats.fifoBytesAvoided += 5;
        }
        GX_FifoSkipPipeBytes(5);
        return;
    }
    if (!EnqueueBpOrFallback(ctx, base, word, GA::GXFlushTextureState)) return;
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpFlush++;
    }
}

PPC_OVERRIDE(GXSetIndirectMask)
{
    // __GXSetIndirectMask @ 8036D400
    if (!HotOrOriginal(ctx, base, s_directHot != 0, GA::GXSetIndirectMask)) return;
    const uint32_t gx = GxDataEa();
    const uint32_t ea = gx + kGxIndImaskOff;
    uint32_t word = GuestU32(ea);
    word = (ctx.r[3] & 0xFF) | (word & 0xFFFFFF00);
    if (!EnqueueBpOrFallback(ctx, base, word, GA::GXSetIndirectMask)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpFlush++;
    }
}

PPC_OVERRIDE(GXInvalidateTexAll)
{
    // @ 8036C930 — Flush; BP 0x66001000; BP 0x66001100; Flush. Preserve that order.
    // A105: pre-fix used EnqueueBpWord(0x661000/0x661100) — those words have reg=0
    // (not 0x66), so typed Apply corrupted GEN_MODE and washed Tropical Resort cyan.
    // SNCP8P encodes TX_INVALTAGS as 0x66 << 24 | value (0x66001000 / 0x66001100).
    EnsureFlags();
    if (!HotOrOriginal(ctx, base, s_directHot != 0 && s_hotTxInval != 0, GA::GXInvalidateTexAll))
        return;
    const uint32_t gx = GxDataEa();
    const uint32_t imask = GuestU32(gx + kGxIndImaskOff);
    auto emitFlush = [&]() -> bool {
        if (IndImaskFlushCanSkip(imask))
        {
            GX_FifoSkipPipeBytes(5);
            if (GfxNative_ProfEnabled())
            {
                std::lock_guard lk(s_statsMu);
                s_stats.directBpFlushSkip++;
                s_stats.fifoBytesAvoided += 5;
            }
            return true;
        }
        if (!EnqueueBpWord(imask)) return false;
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directBpFlush++;
        }
        return true;
    };
    if (!emitFlush())
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXInvalidateTexAll);
        return;
    }
    // BP word = (reg << 24) | value24. Values match SNCP8P 0x66000000+0x1000/0x1100.
    if (!EnqueueBpWord(0x66001000u) || !EnqueueBpWord(0x66001100u))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        ClearDirty(gx);
        return;
    }
    (void)emitFlush();
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpInval++;
    }
}

PPC_OVERRIDE(GXSetTexCoordBias)
{
    // @ 8036A8B0 — bias bits on SU_SSIZE (gx+0x108+4*coord)
    EnsureFlags();
    if (!HotOrOriginal(ctx, base, s_directHot != 0 && s_hotSu != 0, GA::GXSetTexCoordBias)) return;
    const uint32_t gx = GxDataEa();
    const uint32_t stageOff = (ctx.r[3] << 2) & 0xFFFFFFFCu;
    const uint32_t ea = gx + stageOff + kGxSuSsizeOff;
    uint32_t word = GuestU32(ea);
    word = (Rotl(ctx.r[4], 18) & 0x40000) | (word & 0xFFFBFFFF);
    word = (Rotl(ctx.r[5], 19) & 0x80000) | (word & 0xFFF7FFFF);
    if (!EnqueueBpOrFallback(ctx, base, word, GA::GXSetTexCoordBias)) return;
    StoreGuestU32(ea, word);
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpScale++;
    }
}

PPC_OVERRIDE(GXSetTexCoordScale)
{
    // @ 8036C9C0 — void GXSetTexCoordScale(coord, enable, s, t); enable==0 → dirty only.
    EnsureFlags();
    if (!HotOrOriginal(ctx, base, s_directHot != 0 && s_hotSu != 0, GA::GXSetTexCoordScale)) return;
    const uint32_t gx = GxDataEa();
    const uint32_t coord = ctx.r[3];
    const uint32_t enable = ctx.r[4];
    uint32_t dirty = GuestU32(gx + kGxTexScaleDirtyOff);
    const uint32_t bit = (coord & 0x20) ? 0u : (1u << (coord & 31));
    const uint32_t enBit = (coord & 0x20) ? 0u : (enable << (coord & 31));
    dirty = (dirty & ~bit) | enBit;
    StoreGuestU32(gx + kGxTexScaleDirtyOff, dirty);
    if (enable == 0)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directBpScale++;
        }
        return;
    }
    const uint32_t stageOff = (coord << 2) & 0xFFFFFFFCu;
    const uint32_t eaS = gx + stageOff + kGxSuSsizeOff;
    const uint32_t eaT = gx + stageOff + kGxSuTsizeOff;
    const uint32_t sVal = (ctx.r[5] + 0xFFFFFFFFu) & 0xFFFF; // s-1
    const uint32_t tVal = (ctx.r[6] + 0xFFFFFFFFu) & 0xFFFF; // t-1
    uint32_t wordS = GuestU32(eaS);
    uint32_t wordT = GuestU32(eaT);
    wordS = sVal | (wordS & 0xFFFF0000);
    wordT = tVal | (wordT & 0xFFFF0000);
    if (!EnqueueBpWord(wordS) || !EnqueueBpWord(wordT))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXSetTexCoordScale);
        return;
    }
    StoreGuestU32(eaS, wordS);
    StoreGuestU32(eaT, wordT);
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpScale++;
    }
}

PPC_OVERRIDE(GXSetTexCoordCylWrap)
{
    // @ 8036CA40 — cyl-wrap bits on SU_SSIZE/TSIZE; BP only if dirty bit clear
    EnsureFlags();
    if (!HotOrOriginal(ctx, base, s_directHot != 0 && s_hotSu != 0, GA::GXSetTexCoordCylWrap)) return;
    const uint32_t gx = GxDataEa();
    const uint32_t coord = ctx.r[3];
    const uint32_t stageOff = (coord << 2) & 0xFFFFFFFCu;
    const uint32_t eaS = gx + stageOff + kGxSuSsizeOff;
    const uint32_t eaT = gx + stageOff + kGxSuTsizeOff;
    uint32_t wordS = GuestU32(eaS);
    uint32_t wordT = GuestU32(eaT);
    wordS = (Rotl(ctx.r[4], 17) & 0x20000) | (wordS & 0xFFFDFFFF);
    wordT = (Rotl(ctx.r[5], 17) & 0x20000) | (wordT & 0xFFFDFFFF);
    StoreGuestU32(eaS, wordS);
    StoreGuestU32(eaT, wordT);
    const uint32_t bit = (coord & 0x20) ? 0u : (1u << (coord & 31));
    // Original: if ((dirty & bit) == 0) return without FIFO; else emit both BP words.
    if ((GuestU32(gx + kGxTexScaleDirtyOff) & bit) == 0)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directBpScale++;
        }
        return;
    }
    if (!EnqueueBpWord(wordS) || !EnqueueBpWord(wordT))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXSetTexCoordCylWrap);
        return;
    }
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpScale++;
    }
}

PPC_OVERRIDE(GXSetTevSwapMode)
{
    // @ 8036D2B0 — packs ras/tex swap sels into KSEL0 (BP 0xF6) at gx+0x170; dirty |= 3
    if (!HotOrOriginal(ctx, base, s_directKsel != 0, GA::GXSetTevSwapMode)) return;
    const uint32_t gx = GxDataEa();
    uint32_t ras = ctx.r[4];
    uint32_t tex = ctx.r[5];
    if (tex == 255) tex = 0;
    if (ras == 255) ras = 0;
    const uint32_t stage = ctx.r[3];
    const uint32_t ea = gx + kGxTevKsel0Off;
    uint32_t word = GuestU32(ea);
    switch (stage)
    {
    case 0:
        word = (tex & 0x7) | (word & 0xFFFFFFF8);
        word = (Rotl(ras, 3) & 0x38) | (word & 0xFFFFFFC7);
        break;
    case 1:
        word = (Rotl(tex, 6) & 0x1C0) | (word & 0xFFFFFE3F);
        word = (Rotl(ras, 9) & 0xE00) | (word & 0xFFFFF1FF);
        break;
    case 2:
        word = (Rotl(tex, 12) & 0x7000) | (word & 0xFFFF8FFF);
        word = (Rotl(ras, 15) & 0x38000) | (word & 0xFFFC7FFF);
        break;
    case 3:
        word = (Rotl(tex, 18) & 0x1C0000) | (word & 0xFFE3FFFF);
        word = (Rotl(ras, 21) & 0xE00000) | (word & 0xFF1FFFFF);
        break;
    default:
        break;
    }
    if (!EnqueueBpOrFallback(ctx, base, word, GA::GXSetTevSwapMode)) return;
    StoreGuestU32(ea, word);
    StoreGuestU32(gx + kGxDirtyStateOff, GuestU32(gx + kGxDirtyStateOff) | 0x3u);
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpKsel++;
    }
}

// ---- A5e texture-object / TLUT ----

inline uint8_t GuestU8(uint32_t ea) { return *PhysPtr(ea); }

// Guest callback with r3/r4; restores ctx, returns callee r3.
static uint32_t CallGuestR3(PPCContext& ctx, uint8_t* base, uint32_t func, uint32_t r3, uint32_t r4)
{
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = r3;
    ctx.r[4] = r4;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, func);
    const uint32_t ret = ctx.r[3];
    ctx = saved;
    return ret;
}

static uint8_t TexBpRegId(uint32_t which, uint32_t map)
{
    // which: 0=mode0 1=mode1 2=img0 3=img1 4=img2 5=img3 6=tlut
    return GuestU8(kSncp8pGxTexBpIdTableEa + which * 8u + map);
}

static uint32_t PackTexBp(uint8_t regId, uint32_t low24)
{
    return (Rotl((uint32_t)regId, 24) & 0xFF000000u) | (low24 & 0xFFFFFFu);
}

// Returns BP words emitted, or 0 on failure (caller must not ORIGINAL after partial enqueue).
static uint32_t ApplyLoadTexObjPreLoaded(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t region,
                                         uint32_t map)
{
    if (!obj || !region || map > 7u) return 0;

    const uint32_t mode0 = PackTexBp(TexBpRegId(0, map), GuestU32(obj));
    const uint32_t mode1 = PackTexBp(TexBpRegId(1, map), GuestU32(obj + 4));
    const uint32_t img0 = PackTexBp(TexBpRegId(2, map), GuestU32(obj + 8));
    const uint32_t img1 = PackTexBp(TexBpRegId(3, map), GuestU32(region));
    const uint32_t img2 = PackTexBp(TexBpRegId(4, map), GuestU32(region + 4));
    uint32_t img3 = PackTexBp(TexBpRegId(5, map), GuestU32(obj + 0xC));

    if (!EnqueueBpWord(mode0) || !EnqueueBpWord(mode1) || !EnqueueBpWord(img0) || !EnqueueBpWord(img1) ||
        !EnqueueBpWord(img2))
        return 0;

    StoreGuestU32(obj, mode0);
    StoreGuestU32(obj + 4, mode1);
    StoreGuestU32(obj + 8, img0);
    StoreGuestU32(region, img1);
    StoreGuestU32(region + 4, img2);
    StoreGuestU32(obj + 0xC, img3);

    if (!EnqueueBpWord(img3)) return 0;
    uint32_t emitted = 6;

    // flags+0x1F bit1 clear ⇒ colour-index: load TLUT BP via region callback @ gx+0x51C
    if ((GuestU8(obj + 0x1F) & 0x2) == 0)
    {
        const uint32_t gx = GxDataEa();
        const uint32_t cb = GuestU32(gx + kGxTlutRegionCbOff);
        if (!cb) return 0;
        const uint32_t tlutName = GuestU32(obj + 0x18);
        const uint32_t tlutRegion = CallGuestR3(ctx, base, cb, tlutName, 0);
        if (!tlutRegion) return 0;
        const uint32_t tlutWord = PackTexBp(TexBpRegId(6, map), GuestU32(tlutRegion + 4));
        StoreGuestU32(tlutRegion + 4, tlutWord);
        if (!EnqueueBpWord(tlutWord)) return 0;
        emitted++;
    }

    const uint32_t gx = GxDataEa();
    const uint32_t mapOff = (map << 2) & 0xFFFFFFFCu;
    StoreGuestU32(gx + kGxTexImg0CacheOff + mapOff, GuestU32(obj + 8));
    StoreGuestU32(gx + kGxTexMode0CacheOff + mapOff, GuestU32(obj));
    StoreGuestU32(gx + kGxDirtyStateOff, GuestU32(gx + kGxDirtyStateOff) | 0x1u);
    ClearDirty(gx);
    return emitted;
}

PPC_OVERRIDE(GXLoadTexObjPreLoaded)
{
    // void GXLoadTexObjPreLoaded(GXTexObj* obj, GXTexRegion* region, GXTexMapID id); @ 8036C5C0
    if (!HotOrOriginal(ctx, base, s_directTexObj != 0, GA::GXLoadTexObjPreLoaded)) return;
    const uint32_t obj = ctx.r[3];
    const uint32_t region = ctx.r[4];
    const uint32_t map = ctx.r[5];
    const uint32_t n = ApplyLoadTexObjPreLoaded(ctx, base, obj, region, map);
    if (!n)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        // Partial BP may already be queued — do not ORIGINAL (would double-apply).
        return;
    }
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directTexObj++;
        s_stats.directTexObjBp += n;
    }
}

PPC_OVERRIDE(GXLoadTexObj)
{
    // void GXLoadTexObj(GXTexObj* obj, GXTexMapID id); @ 8036C730 — region via gx+0x518 then PreLoaded.
    if (!HotOrOriginal(ctx, base, s_directTexObj != 0, GA::GXLoadTexObj)) return;
    const uint32_t obj = ctx.r[3];
    const uint32_t map = ctx.r[4];
    if (!obj || map > 7u)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXLoadTexObj);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t cb = GuestU32(gx + kGxTexRegionCbOff);
    if (!cb)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXLoadTexObj);
        return;
    }
    const uint32_t region = CallGuestR3(ctx, base, cb, obj, map);
    if (!region)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXLoadTexObj);
        return;
    }
    const uint32_t n = ApplyLoadTexObjPreLoaded(ctx, base, obj, region, map);
    if (!n)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        return;
    }
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directTexObj++;
        s_stats.directTexObjBp += n;
    }
}

static bool EmitIndImaskFlush()
{
    const uint32_t imask = GuestU32(GxDataEa() + kGxIndImaskOff);
    if (IndImaskFlushCanSkip(imask))
    {
        GX_FifoSkipPipeBytes(5);
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directBpFlushSkip++;
            s_stats.fifoBytesAvoided += 5;
        }
        return true;
    }
    if (!EnqueueBpWord(imask)) return false;
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directBpFlush++;
    }
    return true;
}

PPC_OVERRIDE(GXLoadTlut)
{
    // void GXLoadTlut(GXTlutObj* obj, u32 tlut); @ 8036C7C0
    // Flush; BP obj+4; BP region+0; Flush; merge TMEM into obj; copy to region.
    if (!HotOrOriginal(ctx, base, s_directTexObj != 0, GA::GXLoadTlut)) return;
    const uint32_t obj = ctx.r[3];
    const uint32_t tlut = ctx.r[4];
    if (!obj)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXLoadTlut);
        return;
    }
    const uint32_t gx = GxDataEa();
    const uint32_t cb = GuestU32(gx + kGxTlutRegionCbOff);
    if (!cb)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXLoadTlut);
        return;
    }
    const uint32_t region = CallGuestR3(ctx, base, cb, tlut, 0);
    if (!region)
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        PPC_ORIGINAL(GXLoadTlut);
        return;
    }
    if (!EmitIndImaskFlush())
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        return;
    }
    const uint32_t wObj = GuestU32(obj + 4);
    const uint32_t wReg = GuestU32(region);
    if (!EnqueueBpWord(wObj) || !EnqueueBpWord(wReg))
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        return;
    }
    if (!EmitIndImaskFlush())
    {
        if (GfxNative_ProfEnabled())
        {
            std::lock_guard lk(s_statsMu);
            s_stats.directFallback++;
        }
        return;
    }
    // Merge TMEM address bits from region into obj, then mirror into region (+0,+4,+8,+C).
    uint32_t merged = GuestU32(obj);
    merged = (GuestU32(region) & 0x3FFu) | (merged & 0xFFFFFC00u);
    StoreGuestU32(region + 4, merged);
    StoreGuestU32(region + 8, GuestU32(obj + 4));
    StoreGuestU32(region + 0xC, GuestU32(obj + 8));
    StoreGuestU32(obj, merged);
    ClearDirty(gx);
    if (GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_statsMu);
        s_stats.directTlut++;
        s_stats.directTexObjBp += 2; // the two TLUT BP words (flushes counted separately)
    }
}
