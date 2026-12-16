#pragma once
// A86/A94 — Authoritative host-native XF transform state for the Vulkan draw path.
//
// XF memory (0x000–0xFFF): matrices / lights via WriteWords / FloatMem (A86).
// XF registers (guest 0x1000–0x10FF): viewport, projection, lighting ctrl, texgen,
// MATINDEX via WriteRegWords / Reg (A94).
//
// GX FIFO / typed XF writers update these stores; NativeDrawPacket seals XF mem
// from FloatMem(). g_gx.xfmem / g_gx.xfregs are compatibility mirrors only.
#include <cstdint>

namespace NativeTransform
{

constexpr uint32_t kXfMemWords = 0x1000;
constexpr uint32_t kDrawBankWords = 0x680; // A4n Vulkan/D3D upload size
constexpr uint32_t kPosBankBegin = 0x000;
constexpr uint32_t kPosBankEnd = 0x400; // exclusive
constexpr uint32_t kNrmBankBegin = 0x400;
constexpr uint32_t kNrmBankEnd = 0x500;

// Guest XF register file (absolute addr 0x1000 + index).
constexpr uint32_t kXfRegBase = 0x1000;
constexpr uint32_t kXfRegCount = 0x100;
constexpr uint32_t kXfRegEnd = kXfRegBase + kXfRegCount; // exclusive absolute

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
    // A94 XF register file
    uint64_t regWrites = 0;
    uint64_t regWordsWritten = 0;
    uint64_t regIdenticalSkips = 0;
    uint64_t regInvalid = 0;
    uint64_t regReads = 0;
    uint64_t regGeneration = 1;
};

struct State
{
    uint32_t mem[kXfMemWords]{};
    uint32_t regs[kXfRegCount]{}; // guest 0x1000–0x10FF
    uint64_t generation = 1;
    uint64_t regGeneration = 1;
    bool dirty = true;
    uint32_t dirtyBegin = 0;
    uint32_t dirtyEnd = 0; // exclusive; both 0 ⇒ full bank
    Stats stats{};
};

// Default ON. SCR_A86_NATIVE_TRANSFORM=0 restores Flush→g_gx.xfmem (writers still mirror).
// A94 register ownership is always active (no separate opt-out).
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

inline bool IsRegAbs(uint32_t absAddr) { return absAddr >= kXfRegBase && absAddr < kXfRegEnd; }

// Consistent copy of the draw bank (0..kDrawBankWords). Safe against a guest
// thread writing matrices while the GPU thread uploads them.
// Copies the draw bank. Returns the even seqlock value that matches dst,
// or 0xFFFFFFFF if the copy gave up while a write was in progress.
uint32_t CopyDrawBank(uint32_t* dst);
uint32_t WriteSeq();
// True when the live draw bank matches `uploaded` for a stable seqlock value.
// False if they differ or a writer did not settle within the spin limit.
bool DrawBankUnchanged(const uint32_t* uploaded, uint32_t* seqOut);

// Host-endian XF words → authoritative store; mirrors into g_gx.xfmem[addr].
// Returns true if any word differed (caller should dirty / OnXF).
bool WriteWords(uint32_t addr, uint32_t count, const uint32_t* hostWords);

// A108: caller already proved the range differs — write all words + MarkDirtyRange,
// skipping the per-word compare loop (FIFO Imm XF fused decode / typed non-identical).
void WriteWordsForced(uint32_t addr, uint32_t count, const uint32_t* hostWords);

// A94: absolute guest XF addr in [0x1000,0x1100). Invalid ranges bump regInvalid and return false.
// Mirrors into g_gx.xfregs. Returns true if any word differed.
bool WriteRegWords(uint32_t absAddr, uint32_t count, const uint32_t* hostWords);

// A108: known-different XF reg write (same contract as WriteWordsForced).
void WriteRegWordsForced(uint32_t absAddr, uint32_t count, const uint32_t* hostWords);

// Index into regs[0..0xFF]. Out-of-range returns 0 and bumps regInvalid.
uint32_t Reg(uint32_t idx);
float RegFloat(uint32_t idx);
// Absolute guest address (0x1000+idx).
uint32_t RegAbs(uint32_t absAddr);
float RegFloatAbs(uint32_t absAddr);
const uint32_t* RegWordMem();
uint64_t RegGeneration();

void ResetRegs();
// Isolation / bulk g_gx restore: copy mirror → native (diagnostic paths).
void SyncRegsFromMirror();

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
