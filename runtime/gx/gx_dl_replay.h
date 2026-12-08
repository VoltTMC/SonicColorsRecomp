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
};

bool GxDl_ReplayEnabled();
// On cache hit: replay IR and return true.
// On miss: compile+store IR (no execute) and return false — caller RunCommands once.
bool GxDl_TryReplay(uint32_t addr, uint32_t size);
// Nonzero while A177 IR Replay is executing (for A178 vtx cache).
uint32_t GxDl_ReplayActiveAddr();
const DlReplayStats& GxDl_Stats();
void GxDl_ResetStats();
void GxDl_LogStats(const char* tag);
