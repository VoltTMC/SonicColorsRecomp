#pragma once
// A5c: coherent host BP shadow validity / classification (A97: around NativeBP).
// Guest-visible __gx (SNCP8P lbl_807FA960 via __GXData @ 808FC248) remains authoritative
// for game-readable SDK fields; g_gx.bp[] is a compatibility mirror after FIFO/direct apply.
#include <cstdint>

// SNCP8P GXData object (size 0x600). Pointer held at .sdata2:808FC248.
constexpr uint32_t kSncp8pGxDataEa = 0x807FA960u;
constexpr uint32_t kSncp8pGxDataPtrEa = 0x808FC248u;
constexpr uint32_t kGxDirtyFlagsOff = 0x2u;
constexpr uint32_t kGxSuSsizeOff = 0x108u;      // BP 0x30+2*coord (per-coord ×4)
constexpr uint32_t kGxSuTsizeOff = 0x128u;      // BP 0x31+2*coord
constexpr uint32_t kGxTevKsel0Off = 0x170u;     // BP 0xF6 (swap + ksel packed)
constexpr uint32_t kGxIndImaskOff = 0x174u;     // BP 0x0F
constexpr uint32_t kGxTevColorEnvOff = 0x180u;
constexpr uint32_t kGxTevAlphaEnvOff = 0x1C0u;
constexpr uint32_t kGxCmode0Off = 0x220u; // BP 0x41
constexpr uint32_t kGxZmodeOff = 0x228u;  // BP 0x40
constexpr uint32_t kGxTexRegionCbOff = 0x518u;  // GXTexRegionCallback
constexpr uint32_t kGxTlutRegionCbOff = 0x51Cu; // GXTlutRegionCallback
constexpr uint32_t kGxTexImg0CacheOff = 0x564u; // per-map ×4 (TX_SETIMAGE0 shadow)
constexpr uint32_t kGxTexMode0CacheOff = 0x584u; // per-map ×4 (TX_SETMODE0 shadow)
constexpr uint32_t kGxTexScaleDirtyOff = 0x5E4u;
constexpr uint32_t kGxDirtyStateOff = 0x5FCu;

// SNCP8P .sdata GXTex*Ids[8] @ 808F29E0 (mode0..tlut); verified from main.dol.
constexpr uint32_t kSncp8pGxTexBpIdTableEa = 0x808F29E0u;
constexpr uint32_t kGxTexObjSize = 0x20u;

enum class GxBpClass : uint8_t
{
    Ordinary = 0,   // pure state; identical write may skip OnBP
    Special,        // side effects even when value unchanged (or always flush)
    Trigger,        // EFB copy / TLUT / finish / token
    Unknown,
};

struct GxBpRegProf
{
    uint64_t writes = 0;
    uint64_t nops = 0;     // identical ordinary skipped (feeds bpNop)
    uint64_t changes = 0;  // value changed
    uint64_t special = 0;  // classified special/trigger
    uint64_t direct = 0;   // applied via typed direct path
    uint64_t cpuNs = 0;    // A104: GX_ApplyBpWord wall by register
    uint64_t flushNs = 0;  // A104: Render_Flush subset
    uint64_t onBpNs = 0;   // A104: Render_OnBP subset
};

bool GxShadow_BpProfileEnabled();
void GxShadow_Reset();
void GxShadow_InvalidateAll(const char* why);
void GxShadow_InvalidateReg(uint32_t reg);
bool GxShadow_IsValid(uint32_t reg);
uint64_t GxShadow_Generation();
GxBpClass GxShadow_Classify(uint32_t reg);
bool GxShadow_IsSpecial(uint32_t reg); // Special or Trigger

// Shared BP apply (FIFO decode + typed direct). Updates NativeBP (+ mirror), side effects, OnBP.
void GX_ApplyBpWord(uint32_t word);

// A173: apply a run of consecutive FIFO/DL 0x61 packets starting at p (each 5 bytes:
// opcode + BE32 word). Returns bytes consumed. One HasPendingDraw probe; at most one
// Render_Flush for the whole burst (then empty-flush skip for the rest).
size_t GX_ApplyBpBurst(const uint8_t* p, size_t left);
// A192: IR host-endian BP word burst (one pending probe; ≤1 Flush).
void GX_ApplyBpWordBurstHost(const uint32_t* words, size_t count);

void GxShadow_NoteDirectBp(uint32_t reg);
void GxShadow_NoteInvalidation();
void GxShadow_NoteReestablish();
const GxBpRegProf* GxShadow_RegProf(); // [256]
void GxShadow_LogProfile(const char* tag);
