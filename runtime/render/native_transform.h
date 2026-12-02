#pragma once
// A86 — Authoritative host-native XF transform memory for the Vulkan draw path.
//
// Position (0x000–0x3FF) and normal (0x400–0x4FF) matrix banks, plus the rest of the
// 0x680-float draw upload bank, live here. GX FIFO / typed XF writers update this
// store; NativeDrawPacket seals snapshot from it. g_gx.xfmem is a compatibility
// mirror only (debug / pose tools) — not consulted by Flush→Vulkan when enabled.
#include <cstdint>

namespace NativeTransform
{

constexpr uint32_t kXfMemWords = 0x1000;
constexpr uint32_t kDrawBankWords = 0x680; // A4n Vulkan/D3D upload size
constexpr uint32_t kPosBankBegin = 0x000;
constexpr uint32_t kPosBankEnd = 0x400; // exclusive
constexpr uint32_t kNrmBankBegin = 0x400;
constexpr uint32_t kNrmBankEnd = 0x500;

struct Stats
{
    uint64_t writes = 0;
    uint64_t wordsWritten = 0;
    uint64_t posWrites = 0;
    uint64_t nrmWrites = 0;
    uint64_t otherWrites = 0;
    uint64_t identicalSkips = 0;
    uint64_t snapshots = 0;
    uint64_t snapshotBytes = 0;
    uint64_t drawBindNative = 0; // Flush used FloatMem()
    uint64_t drawBindLegacy = 0; // Flush used g_gx.xfmem (opt-out)
};

struct State
{
    uint32_t mem[kXfMemWords]{};
    uint64_t generation = 1;
    bool dirty = true;
    uint32_t dirtyBegin = 0;
    uint32_t dirtyEnd = 0; // exclusive; both 0 ⇒ full bank
    Stats stats{};
};

// Default ON. SCR_A86_NATIVE_TRANSFORM=0 restores Flush→g_gx.xfmem (writers still mirror).
bool Enabled();

State& Live();
const State& LiveConst();

inline uint32_t PosAddr(uint32_t id) { return (id & 63u) * 4u; }
inline uint32_t NrmAddr(uint32_t id) { return 0x400u + (id & 63u) * 3u; }
inline uint32_t PosSlotFromAddr(uint32_t addr) { return (addr / 4u) & 63u; }
inline uint32_t NrmSlotFromAddr(uint32_t addr)
{
    if (addr < kNrmBankBegin) return 0;
    return ((addr - kNrmBankBegin) / 3u) & 63u;
}

inline bool OverlapsPos(uint32_t addr, uint32_t count)
{
    const uint32_t end = addr + count;
    return addr < kPosBankEnd && end > kPosBankBegin;
}
inline bool OverlapsNrm(uint32_t addr, uint32_t count)
{
    const uint32_t end = addr + count;
    return addr < kNrmBankEnd && end > kNrmBankBegin;
}

// Host-endian XF words → authoritative store; mirrors into g_gx.xfmem[addr].
// Returns true if any word differed (caller should dirty / OnXF).
bool WriteWords(uint32_t addr, uint32_t count, const uint32_t* hostWords);

void MarkDirtyRange(uint32_t addr, uint32_t count);
void ConsumeDirty(bool& outDirty, uint32_t& outBegin, uint32_t& outEnd, uint64_t& outGen);

const float* FloatMem();
const uint32_t* WordMem();
uint64_t Generation();

// Copy floatCount words into dst (for seal / tests).
void Snapshot(float* dst, uint32_t floatCount);

const Stats& GetStats();
void ResetStats();

} // namespace NativeTransform
