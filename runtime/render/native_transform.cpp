#include "native_transform.h"

#include "../gx/gx_state.h"

#include <atomic>
#include <cstdlib>
#include <cstring>

namespace NativeTransform
{
namespace
{
State s_live{};
int s_enabled = -1;
// Even = stable. Odd = a writer is in the middle of a matrix. The GPU thread
// retries the copy so a torn matrix cannot reach the vertex shader.
std::atomic<uint32_t> s_writeSeq{ 0 };

void BeginXfWrite()
{
    s_writeSeq.fetch_add(1, std::memory_order_release);
}
void EndXfWrite()
{
    s_writeSeq.fetch_add(1, std::memory_order_release);
}
} // namespace

bool Enabled()
{
    if (s_enabled < 0)
    {
        const char* e = std::getenv("SCR_A86_NATIVE_TRANSFORM");
        s_enabled = (e && e[0] == '0') ? 0 : 1;
    }
    return s_enabled != 0;
}

State& Live() { return s_live; }
const State& LiveConst() { return s_live; }

void MarkDirtyRange(uint32_t addr, uint32_t count)
{
    if (count == 0) return;
    s_live.dirty = true;
    s_live.generation++;
    const uint32_t end = addr + count;
    if (s_live.dirtyEnd == 0 && s_live.dirtyBegin == 0)
    {
        s_live.dirtyBegin = addr;
        s_live.dirtyEnd = end;
        return;
    }
    if (addr < s_live.dirtyBegin) s_live.dirtyBegin = addr;
    if (end > s_live.dirtyEnd) s_live.dirtyEnd = end;
}

bool WriteWords(uint32_t addr, uint32_t count, const uint32_t* hostWords)
{
    if (!hostWords || count == 0) return false;
    BeginXfWrite();
    bool changed = false;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t a = (addr + i) & (kXfMemWords - 1);
        const uint32_t v = hostWords[i];
        if (s_live.mem[a] != v)
        {
            s_live.mem[a] = v;
            changed = true;
        }
        // Compatibility mirror for debug / XFFloat / isolation tools.
        g_gx.xfmem[a] = v;
    }
    s_live.stats.writes++;
    s_live.stats.wordsWritten += count;
    if (OverlapsPos(addr, count)) s_live.stats.posWrites++;
    if (OverlapsNrm(addr, count)) s_live.stats.nrmWrites++;
    if (!OverlapsPos(addr, count) && !OverlapsNrm(addr, count)) s_live.stats.otherWrites++;
    if (changed)
        MarkDirtyRange(addr, count);
    else
        s_live.stats.identicalSkips++;
    EndXfWrite();
    return changed;
}

void WriteWordsForced(uint32_t addr, uint32_t count, const uint32_t* hostWords)
{
    if (!hostWords || count == 0) return;
    BeginXfWrite();
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t a = (addr + i) & (kXfMemWords - 1);
        const uint32_t v = hostWords[i];
        s_live.mem[a] = v;
        g_gx.xfmem[a] = v;
    }
    s_live.stats.writes++;
    s_live.stats.wordsWritten += count;
    if (OverlapsPos(addr, count)) s_live.stats.posWrites++;
    if (OverlapsNrm(addr, count)) s_live.stats.nrmWrites++;
    if (!OverlapsPos(addr, count) && !OverlapsNrm(addr, count)) s_live.stats.otherWrites++;
    MarkDirtyRange(addr, count);
    EndXfWrite();
}

uint32_t WriteSeq()
{
    return s_writeSeq.load(std::memory_order_acquire);
}

bool DrawBankUnchanged(const uint32_t* uploaded, uint32_t* seqOut)
{
    if (!uploaded) return false;
    for (int spin = 0; spin < 16; spin++)
    {
        const uint32_t a = s_writeSeq.load(std::memory_order_acquire);
        if (a & 1u) continue;
        const bool eq = std::memcmp(s_live.mem, uploaded, kDrawBankWords * sizeof(uint32_t)) == 0;
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s_writeSeq.load(std::memory_order_relaxed) != a) continue;
        if (seqOut) *seqOut = a;
        return eq;
    }
    return false;
}

uint32_t CopyDrawBank(uint32_t* dst)
{
    if (!dst) return 0xFFFFFFFFu;
    for (int spin = 0; spin < 16; spin++)
    {
        const uint32_t a = s_writeSeq.load(std::memory_order_acquire);
        if (a & 1u) continue;
        std::memcpy(dst, s_live.mem, kDrawBankWords * sizeof(uint32_t));
        std::atomic_thread_fence(std::memory_order_acquire);
        if (s_writeSeq.load(std::memory_order_relaxed) == a) return a;
    }
    std::memcpy(dst, s_live.mem, kDrawBankWords * sizeof(uint32_t));
    return 0xFFFFFFFFu;
}

bool WriteRegWords(uint32_t absAddr, uint32_t count, const uint32_t* hostWords)
{
    if (!hostWords || count == 0)
    {
        s_live.stats.regInvalid++;
        return false;
    }
    if (absAddr < kXfRegBase || absAddr >= kXfRegEnd)
    {
        s_live.stats.regInvalid++;
        return false;
    }
    const uint32_t begin = absAddr - kXfRegBase;
    if (begin + count > kXfRegCount)
    {
        s_live.stats.regInvalid++;
        return false;
    }
    bool changed = false;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t idx = begin + i;
        const uint32_t v = hostWords[i];
        if (s_live.regs[idx] != v)
        {
            s_live.regs[idx] = v;
            changed = true;
        }
        g_gx.xfregs[idx] = v; // compatibility mirror
    }
    s_live.stats.regWrites++;
    s_live.stats.regWordsWritten += count;
    if (changed)
    {
        s_live.regGeneration++;
        s_live.stats.regGeneration = s_live.regGeneration;
    }
    else
        s_live.stats.regIdenticalSkips++;
    return changed;
}

void WriteRegWordsForced(uint32_t absAddr, uint32_t count, const uint32_t* hostWords)
{
    if (!hostWords || count == 0)
    {
        s_live.stats.regInvalid++;
        return;
    }
    if (absAddr < kXfRegBase || absAddr >= kXfRegEnd)
    {
        s_live.stats.regInvalid++;
        return;
    }
    const uint32_t begin = absAddr - kXfRegBase;
    if (begin + count > kXfRegCount)
    {
        s_live.stats.regInvalid++;
        return;
    }
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t idx = begin + i;
        const uint32_t v = hostWords[i];
        s_live.regs[idx] = v;
        g_gx.xfregs[idx] = v;
    }
    s_live.stats.regWrites++;
    s_live.stats.regWordsWritten += count;
    s_live.regGeneration++;
    s_live.stats.regGeneration = s_live.regGeneration;
}

uint32_t Reg(uint32_t idx)
{
    s_live.stats.regReads++;
    if (idx >= kXfRegCount)
    {
        s_live.stats.regInvalid++;
        return 0;
    }
    return s_live.regs[idx];
}

float RegFloat(uint32_t idx)
{
    union
    {
        uint32_t u;
        float f;
    } c;
    c.u = Reg(idx);
    return c.f;
}

uint32_t RegAbs(uint32_t absAddr)
{
    if (absAddr < kXfRegBase || absAddr >= kXfRegEnd)
    {
        s_live.stats.regInvalid++;
        return 0;
    }
    return Reg(absAddr - kXfRegBase);
}

float RegFloatAbs(uint32_t absAddr)
{
    union
    {
        uint32_t u;
        float f;
    } c;
    c.u = RegAbs(absAddr);
    return c.f;
}

const uint32_t* RegWordMem() { return s_live.regs; }
uint64_t RegGeneration() { return s_live.regGeneration; }

void ResetRegs()
{
    std::memset(s_live.regs, 0, sizeof(s_live.regs));
    std::memset(g_gx.xfregs, 0, sizeof(g_gx.xfregs));
    s_live.regGeneration++;
    s_live.stats.regGeneration = s_live.regGeneration;
}

void SyncRegsFromMirror()
{
    std::memcpy(s_live.regs, g_gx.xfregs, sizeof(s_live.regs));
    s_live.regGeneration++;
    s_live.stats.regGeneration = s_live.regGeneration;
}

void ConsumeDirty(bool& outDirty, uint32_t& outBegin, uint32_t& outEnd, uint64_t& outGen)
{
    outDirty = s_live.dirty;
    outBegin = s_live.dirtyBegin;
    outEnd = s_live.dirtyEnd;
    outGen = s_live.generation;
    s_live.dirty = false;
    s_live.dirtyBegin = 0;
    s_live.dirtyEnd = 0;
}

const float* FloatMem() { return reinterpret_cast<const float*>(s_live.mem); }
const uint32_t* WordMem() { return s_live.mem; }
uint64_t Generation() { return s_live.generation; }

void Snapshot(float* dst, uint32_t floatCount)
{
    if (!dst || floatCount == 0) return;
    const uint32_t n = floatCount > kXfMemWords ? kXfMemWords : floatCount;
    std::memcpy(dst, s_live.mem, (size_t)n * sizeof(float));
    s_live.stats.snapshots++;
    s_live.stats.snapshotBytes += (uint64_t)n * sizeof(float);
}

const Stats& GetStats() { return s_live.stats; }

void ResetStats() { s_live.stats = {}; }

} // namespace NativeTransform
