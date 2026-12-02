#include "native_transform.h"

#include "../gx/gx_state.h"

#include <cstdlib>
#include <cstring>

namespace NativeTransform
{
namespace
{
State s_live{};
int s_enabled = -1;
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
    return changed;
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
