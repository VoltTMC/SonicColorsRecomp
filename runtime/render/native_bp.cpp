#include "native_bp.h"

#include "../gx/gx_state.h"
#include "../gx/gfx_native.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace NativeBP
{
namespace
{
using clock = std::chrono::steady_clock;

struct State
{
    uint32_t regs[kBpRegCount]{};
    uint32_t maskValue = 0xFFFFFF;
    uint64_t generation = 1;
    uint64_t materialGeneration = 1;
    uint64_t pipelineGeneration = 1;
    // BP-derived material fields (A90 CaptureMaterialSnapshot pixel/TEV/GEN_MODE half).
    uint32_t numTexGens = 0;
    uint32_t numColorChans = 0;
    uint32_t psNumTexGens = 0;
    uint32_t numTevStages = 1;
    uint32_t numIndStages = 0;
    uint32_t colorComb[16]{};
    uint32_t alphaComb[16]{};
    uint32_t tevOrder[8]{};
    uint32_t tevInd[16]{};
    uint32_t ksel[8]{};
    uint32_t indOrder = 0;
    uint32_t alphaFunc = 0;
    uint32_t zTexType = 0;
    uint32_t fogType = 0;
    uint32_t pixelFormat = 0;
    uint32_t dstAlphaEnable = 0;
    uint32_t perPixelDepth = 0;
    NativePipeline::StateSnapshot pipe{};
    Stats stats{};
    RegStats regStats[kBpRegCount]{};
};

State s_live{};

struct SemanticDelta
{
    bool material = false;
    bool pipeline = false;
};

int s_profile = -1;
int s_fastPath = -1;

bool ProfileEnabled()
{
    if (s_profile >= 0) return s_profile != 0;
    const char* e = std::getenv("SCR_A103_BP_PROFILE");
    s_profile = (e && e[0] && e[0] != '0') ? 1 : 0;
    return s_profile != 0;
}

bool FastPathEnabled()
{
    if (s_fastPath >= 0) return s_fastPath != 0;
    const char* e = std::getenv("SCR_A103_BP_FASTPATH");
    s_fastPath = !(e && e[0] == '0') ? 1 : 0;
    return s_fastPath != 0;
}

RegRole ClassifyInternal(uint32_t reg)
{
    switch (reg)
    {
    case 0x45:
    case 0x47:
    case 0x48:
    case 0x52:
    case 0x65:
    case 0x66:
        return RegRole::SideEffect;
    default:
        break;
    }
    if (reg >= 0xE0 && reg <= 0xE7) return RegRole::Mixed;
    switch (reg)
    {
    case 0x00:
    case 0x27:
    case 0x40:
    case 0x41:
    case 0x42:
    case 0x43:
    case 0xE8:
    case 0xF1:
    case 0xF3:
    case 0xF5:
        return RegRole::Persistent;
    default:
        break;
    }
    if ((reg >= 0x10 && reg <= 0x1F) || (reg >= 0x28 && reg <= 0x2F) || (reg >= 0xC0 && reg <= 0xDF) ||
        (reg >= 0xF6 && reg <= 0xFD))
        return RegRole::Persistent;
    return RegRole::None;
}

uint32_t GenModeMaterialBits(uint32_t v)
{
    return (v & 0x7F) | (((v >> 10) & 0x1FF) << 10);
}

uint32_t GenModePipelineBits(uint32_t v)
{
    return (v >> 14) & 3;
}

bool MaterialSemanticChanged(uint32_t reg, uint32_t old, uint32_t nv)
{
    switch (reg)
    {
    case 0x00: return GenModeMaterialBits(old) != GenModeMaterialBits(nv);
    // A199: use GEN_MODE regs — derived s_live.num* may be deferred until Flush.
    case 0x27: return ((s_live.regs[0x00] >> 16) & 7) != 0 && ((old ^ nv) & 0xFFFFFF) != 0;
    case 0x42: return ((old ^ nv) & 0x100) != 0;
    case 0x43: return ((old ^ nv) & 0x7) != 0;
    case 0xE8: return ((old ^ nv) & 0x400) != 0;
    case 0xF1: return ((old ^ nv) & 0x00F00000) != 0;
    case 0xF3: return ((old ^ nv) & 0x00FF0000) != 0;
    case 0xF5: return ((old ^ nv) & 0xF) != 0;
    default: break;
    }
    if (reg >= 0x10 && reg <= 0x1F) return ((old ^ nv) & 0x1FFFFF) != 0;
    if (reg >= 0x28 && reg <= 0x2F)
    {
        const uint32_t slot = reg - 0x28;
        const uint32_t numTev = ((s_live.regs[0x00] >> 10) & 15) + 1;
        return (slot * 2 < numTev) && (((old ^ nv) & 0xFFFFFF) != 0);
    }
    if (reg >= 0xC0 && reg <= 0xDF) return ((old ^ nv) & 0xFFFFFF) != 0;
    if (reg >= 0xF6 && reg <= 0xFD) return ((old ^ nv) & 0xFFFFFF) != 0;
    return false;
}

bool PipelineSemanticChanged(uint32_t reg, uint32_t old, uint32_t nv)
{
    switch (reg)
    {
    case 0x00: return GenModePipelineBits(old) != GenModePipelineBits(nv);
    case 0x40: return ((old ^ nv) & 0x1F) != 0;
    case 0x41: return ((old ^ nv) & 0xFFFF) != 0;
    case 0x43: return ((old ^ nv) & 0x7) != 0;
    default: return false;
    }
}

SemanticDelta ClassifySemanticDelta(uint32_t reg, uint32_t old, uint32_t nv)
{
    SemanticDelta d{};
    d.material = MaterialSemanticChanged(reg, old, nv);
    d.pipeline = PipelineSemanticChanged(reg, old, nv);
    return d;
}

void RebuildPipelineSnap()
{
    const uint16_t cmode0 = (uint16_t)(s_live.regs[0x41] & 0xFFFF);
    const uint8_t zmode = (uint8_t)(s_live.regs[0x40] & 0x1F);
    const uint32_t gxCull = (s_live.regs[0x00] >> 14) & 3;
    const uint8_t pf = (uint8_t)(s_live.regs[0x43] & 7);
    NativePipeline::CaptureStateSnapshot(cmode0, zmode, gxCull, pf, s_live.pipe);
    s_live.stats.semanticUpdates++;
}

void RefreshTevOrderSlots()
{
    for (uint32_t i = 0; i < 8; i++)
        s_live.tevOrder[i] = (i * 2 < s_live.numTevStages) ? (s_live.regs[0x28 + i] & 0xFFFFFF) : 0;
}

void RefreshIndOrder()
{
    s_live.indOrder = s_live.numIndStages ? (s_live.regs[0x27] & 0xFFFFFF) : 0;
}

void RefreshPerPixelDepth()
{
    const bool zEnable = (s_live.regs[0x40] & 1) != 0;
    s_live.perPixelDepth = (((s_live.zTexType >> 2) & 3) != 0 && zEnable) ? 1u : 0u;
}

void RefreshFog()
{
    const uint32_t fogc = s_live.regs[0xF1];
    const uint32_t fsel = (fogc >> 21) & 7;
    s_live.fogType = fsel | (((fogc >> 20) & 1) << 3) | (((s_live.regs[0xE8] >> 10) & 1) << 4);
    if (fsel < 2) s_live.fogType = 0;
}

void RefreshAlphaFunc()
{
    const uint32_t af = s_live.regs[0xF3];
    s_live.alphaFunc = ((af >> 16) & 7) | (((af >> 19) & 7) << 3) | (((af >> 22) & 3) << 6);
}

void RefreshZTex()
{
    const uint32_t z = s_live.regs[0xF5];
    s_live.zTexType = (z & 3) | (((z >> 2) & 3) << 2);
    RefreshPerPixelDepth();
}

void ApplyGenMode()
{
    const uint32_t gen = s_live.regs[0x00];
    s_live.numTexGens = gen & 15;
    s_live.numColorChans = (gen >> 4) & 7;
    s_live.psNumTexGens = s_live.numTexGens;
    s_live.numTevStages = ((gen >> 10) & 15) + 1;
    s_live.numIndStages = (gen >> 16) & 7;
    RefreshTevOrderSlots();
    RefreshIndOrder();
    RebuildPipelineSnap();
}

void UpdateSemantics(uint32_t reg, uint32_t nv)
{
    if (reg == 0x00)
    {
        ApplyGenMode();
        return;
    }
    if (reg >= 0xC0 && reg <= 0xDF)
    {
        const uint32_t stage = (reg - 0xC0) / 2;
        if (stage < 16)
        {
            if ((reg & 1) == 0)
                s_live.colorComb[stage] = nv & 0xFFFFFF;
            else
                s_live.alphaComb[stage] = nv & 0xFFFFFF;
            s_live.stats.semanticUpdates++;
        }
        return;
    }
    if (reg >= 0x10 && reg <= 0x1F)
    {
        const uint32_t stage = reg - 0x10;
        if (stage < 16)
        {
            s_live.tevInd[stage] = nv & 0x1FFFFF;
            s_live.stats.semanticUpdates++;
        }
        return;
    }
    if (reg >= 0x28 && reg <= 0x2F)
    {
        RefreshTevOrderSlots();
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg >= 0xF6 && reg <= 0xFD)
    {
        s_live.ksel[reg - 0xF6] = nv & 0xFFFFFF;
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg == 0x27)
    {
        RefreshIndOrder();
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg == 0xF3)
    {
        RefreshAlphaFunc();
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg == 0xF5)
    {
        RefreshZTex();
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg == 0xF1 || reg == 0xE8)
    {
        RefreshFog();
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg == 0x43)
    {
        s_live.pixelFormat = nv & 7;
        RebuildPipelineSnap();
        return;
    }
    if (reg == 0x42)
    {
        s_live.dstAlphaEnable = (nv >> 8) & 1;
        s_live.stats.semanticUpdates++;
        return;
    }
    if (reg == 0x40)
    {
        RefreshPerPixelDepth();
        RebuildPipelineSnap();
        return;
    }
    if (reg == 0x41)
    {
        RebuildPipelineSnap();
        return;
    }
}

void RebuildAllSemantics()
{
    ApplyGenMode();
    for (uint32_t i = 0; i < 16; i++)
    {
        s_live.colorComb[i] = s_live.regs[0xC0 + 2 * i] & 0xFFFFFF;
        s_live.alphaComb[i] = s_live.regs[0xC1 + 2 * i] & 0xFFFFFF;
        s_live.tevInd[i] = s_live.regs[0x10 + i] & 0x1FFFFF;
    }
    for (uint32_t i = 0; i < 8; i++)
        s_live.ksel[i] = s_live.regs[0xF6 + i] & 0xFFFFFF;
    RefreshAlphaFunc();
    RefreshZTex();
    RefreshFog();
    s_live.pixelFormat = s_live.regs[0x43] & 7;
    s_live.dstAlphaEnable = (s_live.regs[0x42] >> 8) & 1;
    RefreshPerPixelDepth();
    RebuildPipelineSnap();
}

// A199: DX11-era Apply stored BP words only; derived TEV/pipe rebuilt at Flush.
static bool s_semanticsDirty = false;
void EnsureSemanticsFresh()
{
    if (!s_semanticsDirty) return;
    RebuildAllSemantics();
    s_semanticsDirty = false;
}

} // namespace

Stats& GetStats() { return s_live.stats; }
void ResetStats()
{
    s_live.stats = Stats{};
    s_live.stats.generation = s_live.generation;
    s_live.stats.materialGeneration = s_live.materialGeneration;
    s_live.stats.pipelineGeneration = s_live.pipelineGeneration;
    std::memset(s_live.regStats, 0, sizeof(s_live.regStats));
}

uint32_t MaskValue() { return s_live.maskValue; }

void SetMaskValue(uint32_t mask)
{
    s_live.maskValue = mask & 0xFFFFFF;
    g_gx.bpMaskValue = s_live.maskValue;
}

uint32_t Reg(uint32_t reg)
{
    if (reg >= kBpRegCount)
    {
        s_live.stats.invalid++;
        return 0;
    }
    return s_live.regs[reg];
}

const uint32_t* RegMem() { return s_live.regs; }
uint64_t Generation() { return s_live.generation; }
uint64_t MaterialGeneration() { return s_live.materialGeneration; }
uint64_t PipelineGeneration() { return s_live.pipelineGeneration; }
RegRole Classify(uint32_t reg) { return ClassifyInternal(reg); }
const RegStats* RegProfile() { return s_live.regStats; }
void NoteSideEffect(uint32_t reg)
{
    if (reg < kBpRegCount) s_live.regStats[reg].sideEffects++;
}

ApplyResult PrepareWord(uint32_t word)
{
    const auto t0 = ProfileEnabled() ? clock::now() : clock::time_point{};
    ApplyResult r{};
    const uint32_t reg = word >> 24;
    const uint32_t val = word & 0xFFFFFF;
    r.reg = reg;

    uint32_t mask = s_live.maskValue;
    s_live.maskValue = 0xFFFFFF;
    g_gx.bpMaskValue = 0xFFFFFF;
    if (mask != 0xFFFFFF) s_live.stats.maskedWrites++;

    if (reg == 0xFE)
    {
        s_live.maskValue = val;
        g_gx.bpMaskValue = val;
        r.isMask = true;
        r.applied = true;
        r.changed = true;
        s_live.stats.maskWrites++;
        s_live.stats.writes++;
        if (ProfileEnabled())
            s_live.stats.prepareNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        return r;
    }
    if (reg >= kBpRegCount)
    {
        s_live.stats.invalid++;
        return r;
    }

    const uint32_t old = s_live.regs[reg];
    const uint32_t nv = (old & ~mask) | (val & mask);
    r.oldValue = old;
    r.newValue = nv;
    r.applied = true;
    r.changed = (nv != old);
    if (!r.changed) s_live.stats.identicalSkips++;
    else s_live.stats.rawChangedWrites++;
    if (reg < kBpRegCount)
    {
        s_live.regStats[reg].writes++;
        if (mask != 0xFFFFFF) s_live.regStats[reg].maskedWrites++;
        if (r.changed) s_live.regStats[reg].effectiveChanges++;
        else s_live.regStats[reg].sameValueSkips++;
    }
    if (ProfileEnabled())
        s_live.stats.prepareNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
    return r;
}

void CommitReg(uint32_t reg, uint32_t value24)
{
    const auto t0 = ProfileEnabled() ? clock::now() : clock::time_point{};
    if (reg >= kBpRegCount)
    {
        s_live.stats.invalid++;
        return;
    }
    const uint32_t nv = value24 & 0xFFFFFF;
    const uint32_t old = s_live.regs[reg];
    s_live.stats.writes++;
    if (old == nv)
    {
        if (!GfxNative_A191Enabled())
        {
            const auto tm = ProfileEnabled() ? clock::now() : clock::time_point{};
            g_gx.bp[reg] = nv;
            if (ProfileEnabled())
                s_live.stats.mirrorNs +=
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tm).count();
        }
        if (ProfileEnabled())
            s_live.stats.commitNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        return;
    }
    s_live.regs[reg] = nv;
    // A191: hot path skips g_gx.bp mirror (BP()/Flush read NativeBP). Debug/archive still
    // sync via SyncFromMirror / explicit ForceReg callers.
    if (!GfxNative_A191Enabled())
    {
        const auto tm = ProfileEnabled() ? clock::now() : clock::time_point{};
        g_gx.bp[reg] = nv; // compatibility mirror
        if (ProfileEnabled())
            s_live.stats.mirrorNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tm).count();
    }

    const SemanticDelta delta = FastPathEnabled() ? ClassifySemanticDelta(reg, old, nv) : SemanticDelta{ true, true };
    if (FastPathEnabled() && !(delta.material || delta.pipeline))
    {
        if (ClassifyInternal(reg) == RegRole::Persistent)
        {
            s_live.stats.semanticNoops++;
            s_live.regStats[reg].semanticNoops++;
            if (GfxNative_A191Enabled()) GfxNative_NoteA191SemanticEarlyOut();
        }
        if (ProfileEnabled())
            s_live.stats.commitNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        return;
    }

    {
        const auto ts = ProfileEnabled() ? clock::now() : clock::time_point{};
        s_live.regStats[reg].semanticCalls++;
        // A199: port of pre-A7v DX11 Apply — store + gen bump only; rebuild at Flush.
        if (GfxNative_A191Enabled())
            s_semanticsDirty = true;
        else
            UpdateSemantics(reg, nv);
        if (ProfileEnabled())
        {
            const uint64_t ns =
                (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - ts).count();
            s_live.stats.semanticNs += ns;
            s_live.regStats[reg].semanticNs += ns;
        }
    }
    {
        const auto tg = ProfileEnabled() ? clock::now() : clock::time_point{};
        s_live.generation++;
        s_live.stats.generation = s_live.generation;
        s_live.regStats[reg].genBumps++;
        // A188: under GX-immediate, Flush builds keys from live BP — skip mat/pipe gen
        // bumps (A140 sticky still uses gens when A187=0).
        if (GfxNative_BpGenSkipEnabled())
        {
            if (delta.material || delta.pipeline) GfxNative_NoteA188BpGenSkip();
        }
        else
        {
            if (delta.material)
            {
                s_live.materialGeneration++;
                s_live.stats.materialGeneration = s_live.materialGeneration;
                s_live.regStats[reg].materialGenBumps++;
            }
            if (delta.pipeline)
            {
                s_live.pipelineGeneration++;
                s_live.stats.pipelineGeneration = s_live.pipelineGeneration;
                s_live.regStats[reg].pipelineGenBumps++;
            }
        }
        if (ProfileEnabled())
            s_live.stats.generationNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tg).count();
    }
    if (ProfileEnabled())
        s_live.stats.commitNs += (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
}

ApplyResult ApplyWord(uint32_t word)
{
    ApplyResult r = PrepareWord(word);
    if (r.isMask || !r.applied || r.reg >= kBpRegCount) return r;
    if (r.changed) CommitReg(r.reg, r.newValue);
    return r;
}

void ForceReg(uint32_t reg, uint32_t value24) { CommitReg(reg, value24); }

void Reset()
{
    std::memset(s_live.regs, 0, sizeof(s_live.regs));
    std::memset(g_gx.bp, 0, sizeof(g_gx.bp));
    s_live.maskValue = 0xFFFFFF;
    g_gx.bpMaskValue = 0xFFFFFF;
    s_live.generation++;
    s_live.materialGeneration++;
    s_live.pipelineGeneration++;
    s_live.stats.generation = s_live.generation;
    s_live.stats.materialGeneration = s_live.materialGeneration;
    s_live.stats.pipelineGeneration = s_live.pipelineGeneration;
    RebuildAllSemantics();
    s_semanticsDirty = false;
}

void SyncFromMirror()
{
    std::memcpy(s_live.regs, g_gx.bp, sizeof(s_live.regs));
    s_live.maskValue = g_gx.bpMaskValue;
    s_live.generation++;
    s_live.materialGeneration++;
    s_live.pipelineGeneration++;
    s_live.stats.generation = s_live.generation;
    s_live.stats.materialGeneration = s_live.materialGeneration;
    s_live.stats.pipelineGeneration = s_live.pipelineGeneration;
    RebuildAllSemantics();
    s_semanticsDirty = false;
}

void FillMaterialBpFields(NativeShader::MaterialSnapshot& snap)
{
    EnsureSemanticsFresh();
    s_live.stats.materialCaptures++;
    snap.numTexGens = s_live.numTexGens;
    snap.numColorChans = s_live.numColorChans;
    snap.psNumTexGens = s_live.psNumTexGens;
    snap.numTevStages = s_live.numTevStages;
    snap.numIndStages = s_live.numIndStages;
    std::memcpy(snap.colorComb, s_live.colorComb, sizeof(snap.colorComb));
    std::memcpy(snap.alphaComb, s_live.alphaComb, sizeof(snap.alphaComb));
    std::memcpy(snap.tevOrder, s_live.tevOrder, sizeof(snap.tevOrder));
    std::memcpy(snap.tevInd, s_live.tevInd, sizeof(snap.tevInd));
    std::memcpy(snap.ksel, s_live.ksel, sizeof(snap.ksel));
    snap.indOrder = s_live.indOrder;
    snap.alphaFunc = s_live.alphaFunc;
    snap.zTexType = s_live.zTexType;
    snap.fogType = s_live.fogType;
    snap.pixelFormat = s_live.pixelFormat;
    snap.dstAlphaEnable = s_live.dstAlphaEnable;
    snap.perPixelDepth = s_live.perPixelDepth;
}

const NativePipeline::StateSnapshot& PipelineSnap()
{
    EnsureSemanticsFresh();
    s_live.stats.pipelineCaptures++;
    return s_live.pipe;
}

uint32_t GenMode() { return s_live.regs[0x00]; }
uint32_t ZMode() { return s_live.regs[0x40]; }
uint32_t Cmode0() { return s_live.regs[0x41]; }
uint32_t PixelFormat() { return s_live.regs[0x43] & 7; }
uint32_t GxCullBits() { return (s_live.regs[0x00] >> 14) & 3; }

void LogProfile(const char* tag)
{
    if (!ProfileEnabled()) return;
    const char* t = tag ? tag : "stats";
    std::printf("[I] A103-%s: bpPrepareMs=%.3f commitMs=%.3f mirrorMs=%.3f semanticMs=%.3f genMs=%.3f "
                "rawChanged=%llu semanticNoops=%llu gen=%llu matGen=%llu pipeGen=%llu\n",
                t, s_live.stats.prepareNs / 1e6, s_live.stats.commitNs / 1e6, s_live.stats.mirrorNs / 1e6,
                s_live.stats.semanticNs / 1e6, s_live.stats.generationNs / 1e6,
                (unsigned long long)s_live.stats.rawChangedWrites, (unsigned long long)s_live.stats.semanticNoops,
                (unsigned long long)s_live.generation, (unsigned long long)s_live.materialGeneration,
                (unsigned long long)s_live.pipelineGeneration);
    for (uint32_t reg = 0; reg < kBpRegCount; reg++)
    {
        const RegStats& rs = s_live.regStats[reg];
        if (!(rs.writes || rs.semanticCalls || rs.sideEffects || rs.semanticNoops)) continue;
        std::printf("[I] A103-%s: reg=%02x role=%d writes=%llu changed=%llu masked=%llu same=%llu sem=%llu "
                    "semNoop=%llu sideFx=%llu gen=%llu matGen=%llu pipeGen=%llu semMs=%.3f\n",
                    t, reg, (int)ClassifyInternal(reg), (unsigned long long)rs.writes,
                    (unsigned long long)rs.effectiveChanges, (unsigned long long)rs.maskedWrites,
                    (unsigned long long)rs.sameValueSkips, (unsigned long long)rs.semanticCalls,
                    (unsigned long long)rs.semanticNoops, (unsigned long long)rs.sideEffects,
                    (unsigned long long)rs.genBumps, (unsigned long long)rs.materialGenBumps,
                    (unsigned long long)rs.pipelineGenBumps, rs.semanticNs / 1e6);
    }
}

} // namespace NativeBP
