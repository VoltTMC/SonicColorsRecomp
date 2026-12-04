#pragma once
// A97 — Authoritative host-native BP state for material / pipeline semantics.
//
// GX FIFO / DL / typed Imm BP writers call ApplyWord. MaterialSnapshot and
// StateSnapshot consumers read semantic state maintained at write time.
// g_gx.bp[] / g_gx.bpMaskValue are compatibility mirrors only.
#include "native_pipeline.h"
#include "native_shader_ir.h"

#include <cstdint>

namespace NativeBP
{

constexpr uint32_t kBpRegCount = 0x100;

struct Stats
{
    uint64_t writes = 0;
    uint64_t maskWrites = 0;
    uint64_t identicalSkips = 0;
    uint64_t invalid = 0;
    uint64_t semanticUpdates = 0;
    uint64_t materialCaptures = 0;
    uint64_t pipelineCaptures = 0;
    uint64_t generation = 1;
};

struct ApplyResult
{
    uint32_t reg = 0;
    uint32_t oldValue = 0;
    uint32_t newValue = 0;
    bool isMask = false;
    bool changed = false;
    bool applied = false; // false ⇒ nop / invalid / mask-only handled
};

Stats& GetStats();
void ResetStats();

// Mask register (guest 0xFE) — also mirrored to g_gx.bpMaskValue.
uint32_t MaskValue();
void SetMaskValue(uint32_t mask);

uint32_t Reg(uint32_t reg);
const uint32_t* RegMem();
uint64_t Generation();

// Peek/prepare one guest BP word: consumes mask (0xFE commits immediately).
// Does NOT store ordinary regs — caller must Flush with prior state, then CommitReg.
ApplyResult PrepareWord(uint32_t word);

// Commit prepared ordinary BP value + mirror + semantic updates.
void CommitReg(uint32_t reg, uint32_t value24);

// ApplyWord = PrepareWord + CommitReg when changed (tests / paths without Flush).
ApplyResult ApplyWord(uint32_t word);

// Force a register value (konst revert in Render_OnBP). Updates mirror + semantics.
void ForceReg(uint32_t reg, uint32_t value24);

void Reset();
void SyncFromMirror(); // isolation / bulk g_gx restore

// BP-derived material fields (no XF / components). Schema matches MaterialSnapshot.
void FillMaterialBpFields(NativeShader::MaterialSnapshot& snap);

// Live typed pipeline snapshot (updated on relevant BP writes).
const NativePipeline::StateSnapshot& PipelineSnap();
// Raw pipeline inputs (for debug / g_dbgNoDepth remask).
uint32_t GenMode();
uint32_t ZMode();
uint32_t Cmode0();
uint32_t PixelFormat();
uint32_t GxCullBits(); // GEN_MODE bits 14..15

} // namespace NativeBP
