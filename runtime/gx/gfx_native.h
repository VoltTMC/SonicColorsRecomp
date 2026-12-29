#pragma once
// A5a–A5c: backend-independent native graphics front-end surface.
// Game-facing code and PPC_OVERRIDE adapters must not see Vk* or D3D11 types.
// Draw submission still flows through GfxDrawBatch → gfx_backend (D3D11/Vulkan).
#include "gfx_draw.h"

#include <cstdint>

// A101 / A5a: SCR_A5A_DIRECT — selected GX SDK XF Imm loads → typed GX-thread commands
// instead of write-gather FIFO bytes. Default ON (`!= '0'`); set env=0 for legacy FIFO.
bool GfxNative_DirectEnabled();

// A101 / A5c: SCR_A5C_DIRECT_BP — selected BP-backed GX SDK calls (TEV/blend/Z)
// → typed BP. Default ON. Independent of SCR_A5A_DIRECT.
bool GfxNative_DirectBpEnabled();

// A101 / A5d: SCR_A5D_DIRECT_HOT — IND_IMASK flush/mask, SU 0x30/0x31 scale, TX_INVAL 0x66.
// SCR_A5D_DIRECT_KSEL — GXSetTevSwapMode (KSEL 0xF6 swap fields). Default ON.
bool GfxNative_DirectHotEnabled();
bool GfxNative_DirectKselEnabled();

// A101 / A5e: SCR_A5E_DIRECT_TEXOBJ — GXLoadTexObj / PreLoaded / GXLoadTlut → typed BP.
// Does not decode/upload textures; only replaces FIFO TX unit BP writes. Default ON.
bool GfxNative_DirectTexObjEnabled();

// A83 / A5g: SCR_A5G_DIRECT_INDEXED_XF — GXLoadPosMtxIndx / GXLoadNrmMtxIndx3x3 → typed
// indexed XF (same GX_ApplyIndexedXf as FIFO 0x20/0x28). Default ON (`!= '0'`).
// DL recording still falls back to FIFO (`PPC_ORIGINAL`).
bool GfxNative_DirectIndexedXfEnabled();

// A85 / A5h: SCR_A5H_DIRECT_INDEXED_XF_EXT — typed Tex/Light indexed XF (banks 14/15,
// FIFO ops 0x30/0x38). Default ON. SNCP8P has no GXLoadTexMtxIndx / GXLoadLightObjIndx
// SDK writers; guest 0x30 is DL-resident FIFO. Host typed enqueue + FIFO decode share
// GfxNativeIndexedXfCmd. Set env=0 to disable tex/light typed enqueue helpers.
bool GfxNative_DirectIndexedXfExtEnabled();

// A83 / A5h: SCR_A5H_INDEXED_XF_PLAYBACK — skip empty Render_Flush inside GX_ApplyIndexedXf
// and use a specialised consecutive indexed-XF decode path (FIFO/DL). Default ON.
bool GfxNative_IndexedXfPlaybackOptEnabled();

// A83 / A5i: SCR_A5I_INDEXED_XF_APPLY — bulk BE→host endian convert + skip Render_OnXF /
// MarkXfDirty when the indexed payload is byte-identical to current xfmem. Default ON.
bool GfxNative_IndexedXfApplyOptEnabled();

// A83 / A5j: SCR_A5J_INDEXED_XF_DISPATCH — specialised consecutive indexed-XF FIFO/DL decode
// with batched opcode notes (atomics). Default ON.
bool GfxNative_IndexedXfDispatchOptEnabled();

// A83 / A5k: SCR_A5K_INDEXED_XF_FLUSH_OPT — optimise non-empty Render_Flush used by indexed XF
// (Vulkan: skip redundant GXTex_Decode when the tex-cache key already hits). Default ON.
bool GfxNative_IndexedXfFlushOptEnabled();

// A104/A170: SCR_A104_BP_DISPATCH — consume consecutive FIFO/DL BP opcodes in one
// dispatch run (LoadBP still per-word). Default ON (A170); =0 per-op dispatch.
bool GfxNative_BpDispatchOptEnabled();

// A173: SCR_A173_BP_BURST — when A170 dispatch is on, apply consecutive 0x61 words via
// GX_ApplyBpBurst (one HasPendingDraw probe; at most one Flush for the run). Default ON;
// =0 restores per-word ApplyBpWord (still bulk-dispatched). Also coalesces drained SyncGPU.
bool GfxNative_BpBurstApplyEnabled();
void GfxNative_NoteA173BpBurst(uint64_t cmds, uint64_t pendingAtStart, uint64_t flushes);
void GfxNative_NoteA173SyncGpuHit();
void GfxNative_NoteA173SyncGpuMiss();

// A104: SCR_A104_XF_IMM_FLUSH_SKIP — ordinary FIFO/DL 0x10 LoadXF skips empty Render_Flush
// when Render_HasPendingDraw() is false (same non-empty gate Flush uses). Default ON.
bool GfxNative_XfImmFlushSkipEnabled();

// A122: SCR_A122_BP_EMPTY_FLUSH_SKIP — GX_ApplyBpWord skips empty Render_Flush when
// !Render_HasPendingDraw() (same nonempty gate as Flush / A104 XF). CommitReg + OnBP stay
// immediate; does not enable A5f OnBP defer. Default ON; =0 restores always-Flush.
bool GfxNative_BpEmptyFlushSkipEnabled();

// A133: SCR_A133_BP_ONBP_SKIP — skip Render_OnBP when the register has no immediate OnBP
// work (only 0x52 EFB, 0x65 TLUT, 0xE0–0xE7 konst/color latch). NativeBP::CommitReg and
// Flush barriers unchanged; does not enable A5f. Default ON; =0 always calls OnBP.
bool GfxNative_BpOnBpSkipEnabled();
void GfxNative_NoteBpOnBpSkip();

// A134: SCR_A134_TEV_IDENT_SKIP — treat identical TEV color/konst BP writes (0xE0–0xE7) as
// A5b nops (nv==old). Triggers (EFB/TLUT/PE/TX_INVAL) unchanged. Default ON; =0 restores
// always-process for Special TEV regs.
bool GfxNative_TevIdentSkipEnabled();
void GfxNative_NoteTevIdentNop();

// A137: SCR_A137_TEV_ONBP_FAST / SCR_A137_GX_DECODE_OPT — handle TEV 0xE0–0xE7 side effects
// inside GX_ApplyBpWord after CommitReg: color (bit23=0) needs no OnBP (NativeBP already
// holds the value); konst (bit23=1) latches g_tevKonst + ForceReg inline. Skips Render_OnBP
// for those regs. Flush/Commit/A134 identical-nop/A133 ordinary-skip/EFB/TLUT unchanged.
// Default ON; =0 restores Render_OnBP for all changing TEV writes.
bool GfxNative_TevOnBpFastEnabled();
void GfxNative_NoteA137TevColorSkip();
void GfxNative_NoteA137TevKonstInline();

// A140: SCR_A140_NESTED_CPU_OPT — sticky InputSnapshot across consecutive draws with
// identical VAT/layout/CP arrays/XF mat indices; Flush prep reuse (material/pipe/tex/
// viewport/VS) when NativeBP mat/pipe gens + A140 tex gen + XF gen + scissor/offset BP
// match; ExpandGx reserve + null-skip. Required Flushes still run; A124/A135/A136/A139
// unchanged. Default ON; =0 restores per-draw capture + full Flush prep.
bool GfxNative_NestedCpuOptEnabled();
void GfxNative_NoteA140InputSnapHit();
void GfxNative_NoteA140InputSnapMiss();
void GfxNative_NoteA140FlushPrepHit();
void GfxNative_NoteA140FlushPrepMiss();

// A160: SCR_A160_NESTED_FLUSH_OPT — when A140 is on, Flush prep sticky ignores XF *mem*
// generation (matrix churn); requires NativeTransform::RegGeneration for material XF regs;
// always FillVS + live viewport on hit; tex miss rebuilds tex maps while keeping mat/pipe;
// SealXf dirty-range memcpy when snap mirrors source. Default ON; =0 restores A140-strict
// xf mem gen match + sticky VS/vp copy + full SealXf. ExpandGx resize path is unconditional.
bool GfxNative_NestedFlushOptEnabled();
void GfxNative_NoteA160FlushPrepFull();
void GfxNative_NoteA160FlushPrepTexPartial();
void GfxNative_NoteA160FlushPrepMiss();

// A161: SCR_A161_DECODE_OPT — skip redundant per-vertex PackedSink memset (GeomAppend
// resize already zeroes); specialised idx16 POS3+NRM+TEX0 packed decode. Default ON.
bool GfxNative_DecodeOptEnabled();

// A178: SCR_A178_DL_VTX_CACHE — opt-in packed DecodePacked cache during A177 IR replay.
// Default OFF (rejected: low hitPct / unique regression).
bool GfxNative_DlVtxCacheEnabled();
void GfxNative_NoteA178DlVtxHit();
void GfxNative_NoteA178DlVtxMiss();

// A179: SCR_A179_IDENT_FAST — indexed XF identical-before-Flush (A107 parity) + BP
// identical skip before PrepareWord. Default ON; =0 restores flush-then-compare / always Prepare.
bool GfxNative_IdxXfIdentFlushSkipEnabled();
bool GfxNative_BpIdentFastEnabled();
void GfxNative_NoteA179IdxXfIdentSkip();
void GfxNative_NoteA179BpIdentFast();

void GfxNative_NoteA161DecodeFast(uint32_t vertCount);
void GfxNative_NoteA161DecodeSlow(uint32_t vertCount);

// A162/A167: SCR_A162_THIN_FLUSH — attempt DX11-like thin SubmitDraw whenever tex is not
// mid-rebuild (A167; A162 required sticky prep). On vs/ps/tex + mat/pipe/tex-gen match with
// LastDrawPacket: SealGeom+SealXf+SealDrawCommand, in-place patch, direct VkGx_DrawPacket
// (skip Assemble/Record/ExecuteFrameCommand). Default ON; =0 full Seal→Assemble→Record→Execute.
// Clear/EFB/XFB stay on FrameCommand.
bool GfxNative_ThinFlushEnabled();

// A181: SCR_A181_IMMEDIATE_FLUSH — DX11-parity baseline. Thin packet reuse ignores material
// generation (shader keys + pipe gen + tex identity gate the shell); draws go through
// VkGx_DrawIndexedImmediate (skip Assemble retain tax when sticky patch works). Default ON;
// =0 restores A162 matGen+pipeGen thin gate + VkGx_DrawPacket only.
bool GfxNative_ImmediateFlushEnabled();
void GfxNative_NoteA181ImmediateHit();
void GfxNative_NoteA181ImmediateMiss();

// A183: SCR_A183_PIPE_THIN_REFRESH — when A181 thin keys/tex match but pipeGen differs,
// SealPipeline + thin patch instead of full Seal→Assemble (blend/Z-only changes). Default ON.
bool GfxNative_PipeThinRefreshEnabled();
void GfxNative_NoteA183PipeThinRefresh();

// A190: DX11 A4A is the only production Flush draw path (VkGx_DrawIndexedA4A).
// A187 SCR_A187_GX_IMMEDIATE is superseded (always on). Sealed SubmitDraw is not used by Flush.
bool GfxNative_GxImmediateEnabled();
void GfxNative_NoteA187LiveDraw();
void GfxNative_NoteA190A4ADraw();

// A188: NativeBP skips material/pipe generation bumps (A191 default OFF under A190).
// When on, Flush rebuilds mat/pipe from live BP and may reuse tex sticky only.
bool GfxNative_BpGenSkipEnabled();
void GfxNative_NoteA188BpGenSkip();
// A191: nest BP/OnBP DX11-cheap — empty EFB Flush skip + semantic early-out notes.
bool GfxNative_A191Enabled();
void GfxNative_NoteA191EfbEmptyFlushSkip();
void GfxNative_NoteA191SemanticEarlyOut();
void GfxNative_NoteA192DlBpIdentSkip(uint64_t words);
// A195: A140 no xfRegGen gate (DX11 sticky shape).
bool GfxNative_A195Enabled();
void GfxNative_NoteA195EfbDirect(); // legacy alias — prefer A197 notes
// A197: Clear / EFB→tex / XFB present call VkGx_* directly (finish A190; no Seal/Record).
void GfxNative_NoteA197DirectClear();
void GfxNative_NoteA197DirectEfb();
void GfxNative_NoteA197DirectXfb();
// A199: pre-A7v DX11 ApplyBp port (inline store + lazy NativeBP semantics).
void GfxNative_NoteA199Dx11Apply();

// A165: SCR_A165_STICKY_VS_SKIP — on A160 full sticky prep, skip FillVSConstants when
// XF mem generation matches the last FillVS (reuse prior vs/flip). Live viewport/scissor
// still run; A166 may skip FillPS. Raises desc stickyFull via stable paramGeneration.
// Default ON; =0 always FillVS on A160 sticky hits.
bool GfxNative_StickyVsSkipEnabled();
void GfxNative_NoteA165StickyVsSkip();
void GfxNative_NoteA165StickyVsFill();

// A166: SCR_A166_STICKY_PS_SKIP — skip FillPSConstants when TEV/konst/fog/ind BP fingerprint
// + tex dims match the last FillPS (covers 0xE0–0xE7 which do not bump material gen).
// Default ON; =0 always FillPS.
bool GfxNative_StickyPsSkipEnabled();
void GfxNative_NoteA166StickyPsSkip();
void GfxNative_NoteA166StickyPsFill();

// A107: SCR_A107_XF_IMM_IDENTICAL_SKIP — Imm XF (FIFO 0x10 + typed ApplyXf) early-outs when
// NativeTransform already holds the payload (memcmp): no Flush, no WriteWords, no OnXF
// (A5i parity). Also aligns typed ApplyXf empty Flush with A104. Default ON; =0 restores
// always-OnXF and always-Flush on typed Imm XF.
bool GfxNative_XfImmIdenticalSkipEnabled();

// A108: SCR_A108_XF_IMM_FIFO_BE_FUSE — FIFO/DL opcode 0x10 Imm XF uses memcpy+bswap BE
// convert, single identity probe, and WriteWordsForced for non-identical payloads (skips
// the second per-word compare). Typed non-identical ApplyXf also uses Forced write.
// Display-list encoding/recording unchanged. Default ON; =0 restores A107 LoadXF staging.
bool GfxNative_XfImmFifoBeFuseEnabled();

// A109: SCR_A109_XF_SEAL_REUSE — SealXf skips memcpy into s_xfSnap when NativeTransform
// generation matches the last sealed snap (packet still points at the shared snap; A7r
// Sync execute unchanged). Default ON; =0 always memcpy.
bool GfxNative_XfSealReuseEnabled();

// A110: SCR_A110_MAT_SEAL_REUSE — MaterialIsSealed may match when Flush has not pre-filled
// shaderParams (hasShaderParams=false); vs/ps equality implies derived params. Default ON;
// =0 restores the A109 ParamsMatchSlot check that required batch.hasShaderParams.
bool GfxNative_MatSealReuseEnabled();

// A111: SCR_A111_PIPE_SEAL_REUSE — SealPipeline reuses the last interned Description when
// StateSnapshot + shader + layoutHash + topology + RT formats match (complete identity).
// Default ON; =0 always FromSealedBatch+Intern.
bool GfxNative_PipeSealReuseEnabled();

// A112: SCR_A112_MAT_MISS_REUSE — on SealMaterial misses, reuse interned Program cached on
// HostShaderIdentity (pure function of MaterialSnapshot) and sticky FromLegacyConstants when
// vs/ps match. Default ON; =0 always rebuild IR/params on every full seal.
bool GfxNative_MatMissReuseEnabled();

// A113: SCR_A113_ASM_REUSE — AssembleDrawPacket sticky-reuses resource Layout (by Program*)
// and SealPrimary Target (by primary generation + pipeline). SubmitDraw assembles into
// LastDrawPacket to skip a mirror copy. Default ON; =0 always rebuild layout/RT.
bool GfxNative_AsmReuseEnabled();

// A114: SCR_A114_MAT_SLOT_FAST — SealMaterial params-only Apply after match/slot fill,
// vs/ps-first ParamsMatchSlot order, skip GxKeysFromSnapshot when Flush keys present.
// Default ON; =0 restores full ApplyMaterialSlot + snap-first match order.
bool GfxNative_MatSlotFastEnabled();

// A115: SCR_A115_SEAL_OPT — skip trusted index revalidation, reuse Flush layout,
// sticky NativeDraw::Command, skip AssembleDrawPacket full memset. Default ON; =0 legacy.
bool GfxNative_SealOptEnabled();

// A116: SCR_A116_RETAIN_REUSE — sticky BuildPacketRetains when layout/draw/pipeline/shader/
// bindings/RT identity match; patch geom/XF slots only. Default ON; =0 always rebuild.
bool GfxNative_RetainReuseEnabled();

// A117: SCR_A117_PACKET_COPY_OPT — skip LastDrawPacket tex payload copy when identity matches;
// sticky retain in-place geom/XF patch. Default ON; =0 always copy / full sticky table copy.
bool GfxNative_PacketCopyOptEnabled();

// A118: SCR_A118_MATERIAL_SEAL_OPT — SealMaterial miss-path: skip sticky param memcmp when
// match already classified MissVsPs for all live slots; bulk FromLegacyConstants memcpy;
// last-written slot first match + last-slot param reuse (no sticky refresh). Default ON.
bool GfxNative_MatSealOptEnabled();

// A119: SCR_A119_VK_EXEC_OPT — Vulkan DrawPacket: skip FNV IR hashing when the sealed
// interned Program* is unchanged from the previous draw. Default ON.
bool GfxNative_VkExecOptEnabled();

// A120: SCR_A120_VK_DESCRIPTOR_OPT — bulk layout-identical dynUbo serialize + skip
// sticky params/bindings refresh (partial set reuse retained). Default ON.
bool GfxNative_VkDescriptorOptEnabled();

// A121: SCR_A121_VK_TEXTURE_OPT — CB-local sticky image-view+sampler reuse. Default ON.
bool GfxNative_VkTextureOptEnabled();

// A83/A85/A93: canonical indexed-XF command both paths produce before native apply.
// Direct: EnqueueIndexedXfCmd / EnqueueXfIdx. FIFO/DL: LoadIndexedXF → MakeFromFifo.
// A93: CP base/stride/guestEa are filled by ResolveIndexedXfCp at ordered apply time
// (after A84 FIFO watermark); guest payload is still read at execute (not enqueue).
struct GfxNativeIndexedXfCmd
{
    uint8_t op = 0;      // FIFO opcode 0x20/0x28/0x30/0x38 (0 if constructed by array only)
    int array = 0;       // CP matrix array (12=pos, 13=nrm, 14=tex, 15=light)
    uint32_t index = 0;  // row index into guest matrix array
    uint32_t size = 0;   // float/words (12 pos / 9 nrm / 12|8 tex / 16 light)
    uint32_t xfAddr = 0; // destination in xfmem (0xFFF)
    // A93 resolved CP observation (valid when cpResolved != 0).
    uint32_t arrayBase = 0;
    uint32_t stride = 0;
    uint32_t guestEa = 0; // arrayBase + index * stride
    uint8_t cpResolved = 0;
};

// CP array from FIFO opcode: 12 + ((op >> 3) & 3).
inline int GfxNative_IndexedXfArrayOfOp(uint8_t op)
{
    return 12 + ((op >> 3) & 3);
}

// FIFO opcode for CP array 12..15 (0 if out of range).
inline uint8_t GfxNative_IndexedXfOpOfArray(int array)
{
    if (array < 12 || array > 15) return 0;
    return (uint8_t)(0x20 + ((array - 12) << 3));
}

GfxNativeIndexedXfCmd GfxNative_MakeIndexedXfFromFifo(uint8_t op, uint32_t word);
// libogc / Revolution GX_LoadTexMtxIdx semantics (GX_DTTMTX0 = 0x40).
// type: 0 = GX_MTX3x4 (12 words), 1 = GX_MTX2x4 (8 words).
GfxNativeIndexedXfCmd GfxNative_MakeTexMtxIndx(uint16_t index, uint32_t texIdx, uint8_t type);
// libogc GX_LoadLightObjIdx: 16 words at 0x600 | (litId << 4).
GfxNativeIndexedXfCmd GfxNative_MakeLightObjIndx(uint16_t index, uint8_t litId);

// Ordered typed enqueue (A84 afterFifoW). Arrays 14/15 require EXT (default on).
bool GfxNative_EnqueueIndexedXfCmd(const GfxNativeIndexedXfCmd& cmd);
// A93: observe CP_ARRAY_BASE/STRIDE into cmd (call only after A84 watermark).
bool GfxNative_ResolveIndexedXfCp(GfxNativeIndexedXfCmd& cmd);
// A93: guest BE → NativeTransform::WriteWords using resolved EA (no live CP re-read).
bool GfxNative_ExecuteIndexedXfNative(const GfxNativeIndexedXfCmd& cmd);
// Resolve CP then ExecuteIndexedXfNative (normal FIFO/typed path).
void GfxNative_ApplyIndexedXfCmd(const GfxNativeIndexedXfCmd& cmd);

// Profiling: SCR_A5A_PROF=1 (or SCR_A5A_DIRECT / SCR_A5C_DIRECT_BP / A5d) accumulates host counters.
// SCR_A5B_PROF=1 enables fine-grained RunCommands category self-times.
// SCR_A5C_BP_PROFILE=1 enables per-BP-register write/nop/special counters.
// Both are read on every gather write and GX command: inline flag reads once resolved
// (-1 until the first call resolves the environment).
extern int g_gfxNativeProfFlag, g_gfxNativeDecodeProfFlag;
bool GfxNative_ProfEnabledSlow();
bool GfxNative_DecodeProfEnabledSlow();
inline bool GfxNative_ProfEnabled()
{
    const int v = __atomic_load_n(&g_gfxNativeProfFlag, __ATOMIC_RELAXED);
    if (v >= 0) [[likely]] return v != 0;
    return GfxNative_ProfEnabledSlow();
}
inline bool GfxNative_DecodeProfEnabled()
{
    const int v = __atomic_load_n(&g_gfxNativeDecodeProfFlag, __ATOMIC_RELAXED);
    if (v >= 0) [[likely]] return v != 0;
    return GfxNative_DecodeProfEnabledSlow();
}

enum class GfxDecodeCat : uint8_t
{
    Cp = 0,
    XfImm,
    XfIdx,
    Bp,
    DlCall,   // CallDisplayList wall (includes nested RunCommands)
    Draw,     // Render_Draw wall
    Dispatch, // opcode decode / layout / bookkeeping self (approx)
    Count
};

struct GfxNativeStats
{
    uint64_t fifoBytesIn = 0;         // bytes entering Gather (non-DL)
    uint64_t fifoBytesDecoded = 0;    // top-level FIFO bytes only (no nested DL)
    uint64_t dlBytesDecoded = 0;      // bytes consumed inside display lists
    uint64_t cmdsDecoded = 0;         // top-level + nested complete opcodes
    uint64_t drawOps = 0;
    uint64_t dlCalls = 0;
    uint64_t xfLoads = 0;             // FIFO-path XF (0x10 / indexed)
    uint64_t bpLoads = 0;
    uint64_t bpNop = 0;               // identical ordinary BP skipped (A5b/A5c; requires valid shadow)
    uint64_t cpLoads = 0;
    uint64_t directXf = 0;            // typed XF via overrides (pos/nrm/tex)
    uint64_t directPos = 0;
    uint64_t directNrm = 0;
    uint64_t directTex = 0;
    uint64_t directBp = 0;            // typed BP via A5c overrides
    uint64_t directBpBlend = 0;
    uint64_t directBpZ = 0;
    uint64_t directBpTev = 0;
    uint64_t directBpPeBit = 0;       // color/alpha update
    uint64_t directBpFlush = 0;       // A5d: FlushTextureState / SetIndirectMask
    uint64_t directBpFlushSkip = 0;   // A5d/A105: IND_IMASK flush skipped (shadow valid + value match)
    uint64_t directBpScale = 0;       // A5d: SU_SSIZE/TSIZE (0x30/0x31)
    uint64_t directBpInval = 0;       // A5d: TX_INVALTAGS 0x66
    uint64_t directBpKsel = 0;        // A5d: KSEL / swap mode
    uint64_t directTexObj = 0;        // A5e: LoadTexObj / PreLoaded calls
    uint64_t directTexObjBp = 0;      // A5e: BP words from texobj path
    uint64_t directTlut = 0;          // A5e: GXLoadTlut calls
    uint64_t directIdxXf = 0;         // A5g/A85: typed indexed XF ops
    uint64_t directIdxPos = 0;        // A5g: PosMtxIndx
    uint64_t directIdxNrm = 0;        // A5g: NrmMtxIndx3x3
    uint64_t directIdxTex = 0;        // A85: TexMtxIndx (array 14 / op 0x30)
    uint64_t directIdxLight = 0;      // A85: LightObjIndx (array 15 / op 0x38)
    uint64_t idxXfNativeApply = 0;    // A93: ExecuteIndexedXfNative invocations
    uint64_t idxXfNativeTex = 0;      // A93: native apply array 14
    uint64_t idxXfNativeLight = 0;    // A93: native apply array 15
    uint64_t idxXfCompatApply = 0;    // A93: GX_ApplyIndexedXf entry (compat/oracle only)
    uint64_t idxXfInvalid = 0;        // A93: bad array/size rejected
    uint64_t idxXfUnresolved = 0;     // A93: Execute called without Resolve
    uint64_t idxXfCpResolveNs = 0;    // A93: CP resolve self-time
    uint64_t idxXfNativePrepNs = 0;   // A93: resolve+validate before guest read
    uint64_t fifoIdxOp20 = 0;         // A5h: FIFO/DL decode counts by opcode
    uint64_t fifoIdxOp28 = 0;
    uint64_t fifoIdxOp30 = 0;
    uint64_t fifoIdxOp38 = 0;
    uint64_t fifoIdxTop = 0;          // A5h: indexed XF outside display lists
    uint64_t fifoIdxDl = 0;           // A5h: indexed XF during DL playback
    uint64_t idxXfFlushSkip = 0;      // A5h: empty Flush skipped in ApplyIndexedXf
    uint64_t idxXfFlushCall = 0;      // A5h: Flush actually called from ApplyIndexedXf
    uint64_t idxXfApply = 0;          // A5i: ApplyIndexedXf invocations (all paths)
    uint64_t idxXfGuestBytes = 0;     // A5i: guest payload bytes read
    uint64_t idxXfIdentical = 0;      // A5i: payload matched xfmem (dirty skipped when APPLY=1)
    uint64_t idxXfChanged = 0;        // A5i: payload differed → dirty marked
    uint64_t idxXfApplyNs = 0;        // A5i: self-time inside ApplyIndexedXf (excl. Flush)
    uint64_t idxXfGuestNs = 0;        // A5i: guest read + endian convert + xfmem write
    uint64_t idxXfOnXfNs = 0;         // A5i: Render_OnXF wall from Apply
    uint64_t idxXfFlushNs = 0;        // A5j: Render_Flush wall inside Apply (excl. empty skip)
    uint64_t idxXfDispatchNs = 0;     // A5j: exclusive idx case wall minus Apply+Flush (FIFO/DL)
    uint64_t idxXfDispatchRuns = 0;   // A5j: consecutive idx decode runs
    uint64_t idxXfDispatchCmds = 0;   // A5j: cmds consumed by specialised dispatch
    uint64_t idxXfNoteNs = 0;         // A5j: time spent in idx Note* helpers (overhead)
    uint64_t xfImmFlushSkip = 0;      // A104: empty Render_Flush skipped for FIFO 0x10
    uint64_t xfImmFlushCall = 0;      // A104: Render_Flush actually entered for FIFO 0x10
    uint64_t bpEmptyFlushSkip = 0;    // A122: empty Render_Flush skipped in GX_ApplyBpWord
    uint64_t bpOnBpSkip = 0;          // A133: no-op Render_OnBP skipped
    uint64_t bpOnBpCall = 0;          // A133: Render_OnBP invoked
    uint64_t tevIdentNop = 0;         // A134: identical 0xE0–0xE7 skipped
    uint64_t a137TevColorSkip = 0;    // A137: changing TEV color OnBP skipped (Commit owns color)
    uint64_t a137TevKonstInline = 0;  // A137: konst latch+ForceReg inlined (no Render_OnBP)
    uint64_t a140InputSnapHit = 0;    // A140: sticky InputSnapshot reuse
    uint64_t a140InputSnapMiss = 0;   // A140: InputSnapshot recapture
    uint64_t a140FlushPrepHit = 0;    // A140: Flush prep sticky reuse
    uint64_t a140FlushPrepMiss = 0;   // A140: full Flush prep
    uint64_t a160FlushPrepFull = 0;   // A160: mat/pipe/tex sticky (xf mem ignored)
    uint64_t a160FlushPrepTexPartial = 0; // A160: mat/pipe sticky, tex rebuilt
    uint64_t a160FlushPrepMiss = 0;   // A160: full Flush prep under A160 accounting
    uint64_t a161DecodeFastVerts = 0; // A161: specialised packed decode verts
    uint64_t a161DecodeFastDraws = 0;
    uint64_t a165StickyVsSkip = 0; // A165: FillVS skipped (XF gen stable)
    uint64_t a165StickyVsFill = 0; // A165: FillVS ran on A160 sticky hit
    uint64_t a166StickyPsSkip = 0; // A166: FillPS skipped (BP fingerprint match)
    uint64_t a166StickyPsFill = 0;
    uint64_t a178DlVtxHit = 0;
    uint64_t a178DlVtxMiss = 0;
    uint64_t a179IdxXfIdentSkip = 0;  // A179: indexed XF identical before Flush
    uint64_t a179BpIdentFast = 0;     // A179: BP identical before PrepareWord
    uint64_t a181ImmediateHit = 0;    // A181: immediate thin-shell reuse
    uint64_t a181ImmediateMiss = 0;   // A181: fell through to full seal
    uint64_t a183PipeThinRefresh = 0; // A183: pipeGen-only thin refresh
    uint64_t a187LiveDraw = 0;        // A187: GX-immediate live draws
    uint64_t a188BpGenSkip = 0;       // A188: skipped mat/pipe gen bumps
    uint64_t a190A4ADraw = 0;         // A190: Flush → VkGx_DrawIndexedA4A
    uint64_t a191EfbEmptyFlushSkip = 0; // A191: DoEFBCopy skipped empty Flush
    uint64_t a191SemanticEarlyOut = 0;  // A191: CommitReg no semantic delta
    uint64_t a192DlBpIdentSkip = 0;     // A192: IR BpRun all-identity words skipped
    uint64_t a195EfbDirect = 0;         // legacy; A197 bumps a197DirectEfb
    uint64_t a197DirectClear = 0;       // A197: VkGx_ClearEfb direct
    uint64_t a197DirectEfb = 0;         // A197: VkGx_CopyEfbToTexture direct
    uint64_t a197DirectXfb = 0;         // A197: VkGx_PresentXfb + EndFrame direct
    uint64_t a173BpBurstRuns = 0;     // A173: GX_ApplyBpBurst invocations
    uint64_t a173BpBurstCmds = 0;     // A173: BP words applied in bursts
    uint64_t a173BpBurstPending = 0;  // A173: bursts that started with pending draw
    uint64_t a173BpBurstFlushes = 0;  // A173: Flushes inside bursts (≤1/run typical)
    uint64_t a173SyncGpuHit = 0;      // A173: SyncGPU already-drained early out
    uint64_t a173SyncGpuMiss = 0;     // A173: SyncGPU waited on ring/typed
    uint64_t a161DecodeSlowVerts = 0; // A161: general DecodeInto packed path
    uint64_t a161DecodeSlowDraws = 0;
    uint64_t bpEmptyFlushCall = 0;    // A122: Render_Flush entered from GX_ApplyBpWord
    uint64_t xfImmApply = 0;          // A107: Imm XF apply invocations (FIFO + typed)
    uint64_t xfImmIdentical = 0;      // A107: payload matched NativeTransform
    uint64_t xfImmChanged = 0;        // A107: payload differed
    uint64_t xfImmOnXfSkip = 0;       // A107: Render_OnXF skipped (identical + opt on)
    // A108: Imm XF origin + fused FIFO BE path.
    uint64_t xfImmFifo = 0;           // FIFO/DL opcode 0x10 LoadXF applies
    uint64_t xfImmFifoDl = 0;         // of which inside CallDisplayList
    uint64_t xfImmFifoTop = 0;        // of which top-level FIFO (not nested DL)
    uint64_t xfImmTyped = 0;          // typed ApplyXf / A5a direct
    uint64_t xfImmFused = 0;          // A108 fused FIFO LoadXF path taken
    uint64_t xfImmForcedWrite = 0;    // WriteWordsForced / WriteRegWordsForced used
    uint64_t xfImmBeNs = 0;           // exclusive BE convert time (FIFO LoadXF)
    uint64_t xfImmIdentNs = 0;        // exclusive identity probe time
    uint64_t xfImmWriteNs = 0;        // exclusive NativeTransform write time
    uint64_t xfImmFlushNs = 0;        // exclusive Render_Flush wall entered from Imm XF
    uint64_t xfImmWords = 0;          // words converted/written on Imm XF path
    // A5k: Render_Flush exclusive breakdown (CPU; no GPU wait attribution).
    uint64_t flushIdxOrigin = 0;      // Flush entered from ApplyIndexedXf
    uint64_t flushOtherOrigin = 0;    // Flush from other GX / draw / frame paths
    uint64_t flushEmpty = 0;          // early-out (no pending indices / not ready)
    uint64_t flushNonEmpty = 0;       // drained geometry
    uint64_t flushBatches = 0;        // non-empty flush count (= drained host batches)
    uint64_t flushVerts = 0;          // pending verts at non-empty flush
    uint64_t flushIndices = 0;        // pending indices at non-empty flush
    uint64_t flushMaxVerts = 0;       // max pending verts observed
    uint64_t flushMaxIndices = 0;     // max pending indices observed
    uint64_t flushTexDecodeNs = 0;    // CPU GXTex_Decode inside FlushVulkan
    uint64_t flushTexDecodeSkip = 0;  // A5k: RAM tex maps that skipped decode (cache hit)
    uint64_t flushTexDecodeMaps = 0;  // RAM tex maps that decoded
    uint64_t flushPrepNs = 0;         // D3D FillVS/PS + GetTexture / VK batch prep excl decode
    uint64_t flushSubmitNs = 0;       // D3D DrawIndexed / VkGx_Draw wall
    uint64_t flushBodyNs = 0;         // exclusive non-empty Flush body (both backends)
    uint64_t flushVk = 0;             // non-empty Vulkan flushes
    uint64_t flushD3d = 0;            // non-empty D3D11 flushes
    uint64_t directFallback = 0;
    uint64_t directDlRecord = 0;      // fell back because RecordingToRAM
    uint64_t fifoBytesAvoided = 0;
    uint64_t gatherNs = 0;
    // decodeNs: TOP-LEVEL RunCommands wall only (excludes nested double-count).
    uint64_t decodeNs = 0;
    // decodeNestedNs: sum of in-DL RunCommands walls (subset of DlCall inclusive).
    uint64_t decodeNestedNs = 0;
    uint64_t typedApplyNs = 0;
    uint64_t catNs[(size_t)GfxDecodeCat::Count]{};
    uint64_t catCount[(size_t)GfxDecodeCat::Count]{};
    uint64_t bpDispatchNs = 0;       // A104: BP decode/dispatch excl. handler work
    uint64_t bpDispatchCmds = 0;     // consecutive BP ops consumed by A104 path
    uint64_t bpHandlerNs = 0;        // A104: GX_ApplyBpWord wall (incl. NativeBP + side effects)
    uint64_t bpFlushNs = 0;          // A104: Render_Flush inside GX_ApplyBpWord
    uint64_t bpOnBpNs = 0;           // A104: Render_OnBP wall inside GX_ApplyBpWord
    uint64_t opcodeCount[256]{};
    uint64_t opcodeInclNs[256]{};
    uint64_t opcodeExclNs[256]{};
};

const GfxNativeStats& GfxNative_Stats();
void GfxNative_StatsReset();
void GfxNative_LogStats(const char* tag);

// Ordered typed XF load (GX thread). afterFifoW is captured inside.
bool GfxNative_EnqueueXfImm(uint32_t addr, uint32_t count, const uint32_t* words, bool wordsAreBE);

// Ordered typed BP write (full word = reg<<24 | val24). afterFifoW captured inside.
bool GfxNative_EnqueueBp(uint32_t word);

// Apply typed cmds with afterFifoW <= fifoBytesDecoded. Watermark must be the
// count of FIFO bytes *decoded* (not merely copied from the ring); indexed XF
// reads CP array base/stride at apply time and requires prior CP writes first.
void GfxNative_DrainReady(size_t fifoBytesDecoded);

// Peek head typed-cmd watermark (false if ring empty).
bool GfxNative_PeekTypedAfterFifoW(size_t& outAfterFifoW);

// A98: typed queue depth (W-R) for watchdog liveness.
uint32_t GfxNative_TypedPending();

// A99: true if the typed head is ready to apply at the given decoded watermark
// (afterFifoW <= fifoBytesDecoded). Used so the GPU thread does not sleep while
// typed-only work remains after the FIFO ring has caught up.
bool GfxNative_TypedReady(size_t fifoBytesDecoded);

void GfxNative_NoteGather(uint64_t bytes, uint64_t ns);
// topLevel: false when RunCommands is executing a display list body.
void GfxNative_NoteDecode(uint64_t bytes, uint64_t cmds, uint64_t ns, bool topLevel);
void GfxNative_NoteOpcode(uint8_t op, uint64_t count = 1);
void GfxNative_NoteOpcodeTiming(uint8_t op, uint64_t count, uint64_t inclusiveNs, uint64_t exclusiveNs);
void GfxNative_NoteOpcodeTimingMix(uint64_t op20, uint64_t op28, uint64_t op30, uint64_t op38,
                                   uint64_t inclusiveNs, uint64_t exclusiveNs);
void GfxNative_NoteDecodeCat(GfxDecodeCat cat, uint64_t ns);
void GfxNative_NoteBpNop();
void GfxNative_NoteXfImmFlush(bool skipped);
void GfxNative_NoteBpEmptyFlush(bool skipped);
void GfxNative_NoteBpOnBpCall();
void GfxNative_NoteXfImmApply(bool identical, bool skippedOnXf);
void GfxNative_NoteXfImmOrigin(bool fromFifo, bool inDisplayList, bool fused, bool forcedWrite);
void GfxNative_NoteXfImmStage(uint64_t beNs, uint64_t identNs, uint64_t writeNs, uint64_t words,
                              uint64_t flushNs = 0);
void GfxNative_NoteBpDispatch(uint64_t dispatchExclusiveNs, uint64_t cmds);
void GfxNative_NoteBpHandler(uint64_t handlerNs, uint64_t flushNs, uint64_t onBpNs);
// A5h: FIFO/DL indexed-XF opcode accounting (op in {0x20,0x28,0x30,0x38}).
void GfxNative_NoteIndexedXfFifo(uint8_t op, bool inDisplayList);
void GfxNative_NoteIndexedXfFlush(bool skipped);
// A5i: guest-read / apply accounting (bytes = size*4; identical ⇒ dirty skip when APPLY=1).
void GfxNative_NoteIndexedXfApply(uint32_t guestBytes, bool identical, bool calledOnXf, uint64_t guestNs,
                                  uint64_t onXfNs, uint64_t applyNs, uint64_t flushNs = 0);
void GfxNative_NoteIndexedXfCompatApply();
void GfxNative_NoteIndexedXfNativeApply(int array, uint64_t resolveNs, uint64_t prepNs);
// A5j: batch FIFO/opcode notes for a consecutive idx run (one atomic update set).
void GfxNative_NoteIndexedXfFifoBatch(uint64_t op20, uint64_t op28, uint64_t op30, uint64_t op38,
                                      bool inDisplayList, uint64_t cmdCount);
void GfxNative_NoteIndexedXfDispatch(uint64_t dispatchExclusiveNs, uint64_t cmds, uint64_t noteNs);
// A5k: Flush origin + exclusive breakdown (called from renderer; atomics).
void GfxNative_NoteFlushBegin(bool fromIndexedXf, bool empty, uint32_t vertCount, uint32_t indexCount);
void GfxNative_NoteFlushDetail(uint64_t bodyNs, uint64_t texDecodeNs, uint64_t prepNs, uint64_t submitNs,
                               uint64_t texDecodeSkip, uint64_t texDecodeMaps, bool vulkan);
