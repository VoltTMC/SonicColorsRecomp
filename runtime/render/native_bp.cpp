#include "native_bp.h"

#include "../gx/gx_state.h"

#include <cstring>

namespace NativeBP
{
namespace
{

struct State
{
    uint32_t regs[kBpRegCount]{};
    uint32_t maskValue = 0xFFFFFF;
    uint64_t generation = 1;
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
};

State s_live{};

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

} // namespace

Stats& GetStats() { return s_live.stats; }
void ResetStats() { s_live.stats = Stats{}; s_live.stats.generation = s_live.generation; }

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

ApplyResult PrepareWord(uint32_t word)
{
    ApplyResult r{};
    const uint32_t reg = word >> 24;
    const uint32_t val = word & 0xFFFFFF;
    r.reg = reg;

    uint32_t mask = s_live.maskValue;
    s_live.maskValue = 0xFFFFFF;
    g_gx.bpMaskValue = 0xFFFFFF;

    if (reg == 0xFE)
    {
        s_live.maskValue = val;
        g_gx.bpMaskValue = val;
        r.isMask = true;
        r.applied = true;
        r.changed = true;
        s_live.stats.maskWrites++;
        s_live.stats.writes++;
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
    return r;
}

void CommitReg(uint32_t reg, uint32_t value24)
{
    if (reg >= kBpRegCount)
    {
        s_live.stats.invalid++;
        return;
    }
    const uint32_t nv = value24 & 0xFFFFFF;
    s_live.stats.writes++;
    if (s_live.regs[reg] == nv)
    {
        g_gx.bp[reg] = nv;
        return;
    }
    s_live.regs[reg] = nv;
    g_gx.bp[reg] = nv; // compatibility mirror
    s_live.generation++;
    s_live.stats.generation = s_live.generation;
    UpdateSemantics(reg, nv);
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
    s_live.stats.generation = s_live.generation;
    RebuildAllSemantics();
}

void SyncFromMirror()
{
    std::memcpy(s_live.regs, g_gx.bp, sizeof(s_live.regs));
    s_live.maskValue = g_gx.bpMaskValue;
    s_live.generation++;
    s_live.stats.generation = s_live.generation;
    RebuildAllSemantics();
}

void FillMaterialBpFields(NativeShader::MaterialSnapshot& snap)
{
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
    s_live.stats.pipelineCaptures++;
    return s_live.pipe;
}

uint32_t GenMode() { return s_live.regs[0x00]; }
uint32_t ZMode() { return s_live.regs[0x40]; }
uint32_t Cmode0() { return s_live.regs[0x41]; }
uint32_t PixelFormat() { return s_live.pixelFormat; }
uint32_t GxCullBits() { return (s_live.regs[0x00] >> 14) & 3; }

} // namespace NativeBP
