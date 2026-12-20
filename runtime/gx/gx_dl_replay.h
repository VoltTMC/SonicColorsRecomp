#pragma once
// A177: hash-keyed display-list IR — compile once, replay without re-parsing opcodes.
#include <cstddef>
#include <cstdint>

struct DlReplayStats
{
    uint64_t lookups = 0;
    uint64_t hits = 0;
    uint64_t misses = 0;
    uint64_t compiles = 0;
    uint64_t replayCmds = 0;
    uint64_t hashNs = 0;
    uint64_t compileNs = 0;
    uint64_t replayNs = 0;
    uint64_t runNs = 0;   // RunCommands after a replay miss
    uint64_t stampNs = 0;
    uint64_t hashBytes = 0;
    uint64_t hashSkips = 0;      // hashes skipped: no line of the list flushed or written since
    uint64_t hashSkipBytes = 0;
    uint64_t reuse = 0;
    uint64_t rebuild = 0;
    uint64_t spanReplay = 0;
    uint64_t spanWalk = 0;
    uint64_t spanOverflow = 0;
    uint64_t spanTape = 0;
    uint64_t spanSeenMax = 0;
    // SCR_DL_STAB=1 only. Verts in replayed DLs whose position-array sample matched
    // the previous replay of that list (first replay of a list counts as a miss).
    uint64_t stabVerts = 0;
    uint64_t stabHitVerts = 0;
};

bool GxDl_ReplayEnabled();
// On cache hit: replay IR and return true.
// On miss: compile+store IR (no execute) and return false — caller RunCommands once.
bool GxDl_TryReplay(uint32_t addr, uint32_t size);
// Nonzero while A177 IR Replay is executing (for A178 vtx cache).
uint32_t GxDl_ReplayActiveAddr();
const DlReplayStats& GxDl_Stats();
void GxDl_NoteRunNs(uint64_t ns);
void GxDl_ResetStats();
void GxDl_LogStats(const char* tag);
