// Particle effects at unlocked frame rates.
//
// The particle library is NW4R EF (version string at 0x807A99C8). It has no dt: one
// EffectSystem::Calc (fn_80570950, per effect group) moves every emitter and particle
// one 1/60 s frame. Its only caller is the EffectManager_Scene task update
// (fn_800B425C), which runs Calc for groups 0..6 `frames` times, where `frames` is the
// update info's +4 field (MainFrameUpdate's {f32 dt, s32 frames}: 2 at 30 FPS, 1 at 60).
//
// Unlocked mode keeps frames = 1 and runs one step per host frame, so particles ran
// at the host rate (twice as fast at 120 FPS). Here frames becomes the whole 1/60 s
// ticks in the game time this step was given, with the remainder carried over: EF
// still advances 60 times per game second, and a step with no whole tick only
// refreshes the effect camera. Fixed 30/60 modes are left as they are.
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../perf.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

bool Enabled()
{
    static int c = -1;
    if (c < 0)
    {
        const char* v = std::getenv("SCR_EFFECT_60");
        c = (v && v[0] == '0') ? 0 : 1;
    }
    return c != 0 && Perf_UnlockedVariableDt();
}

bool IsGuestEa(uint32_t ea)
{
    const uint32_t top = ea >> 28;
    return ea && (top == 0x8 || top == 0x9);
}

double s_tickAcc = 0.0;   // guest thread only: 1/60 s ticks not yet run

} // namespace

PPC_OVERRIDE(EffectManagerCalc)
{
    const uint32_t info = ctx.r[4];
    if (!Enabled() || !IsGuestEa(info))
    {
        s_tickAcc = 0.0;
        PPC_ORIGINAL(EffectManagerCalc);
        return;
    }

    const uint32_t frames = Read32(info + 4);
    const uint32_t dtBits = Read32(info + 0);
    float dt;
    std::memcpy(&dt, &dtBits, 4);
    if ((int32_t)frames <= 0 || !(dt > 0.0f) || dt > 0.25f)
    {
        // Paused or odd step: leave it to the game.
        PPC_ORIGINAL(EffectManagerCalc);
        return;
    }

    s_tickAcc += (double)dt * 60.0;
    int ticks = (int)std::floor(s_tickAcc + 1e-4);   // absorb float error at exact 60
    if (ticks > 4) { ticks = 4; s_tickAcc = 0.0; }
    else s_tickAcc = std::max(0.0, s_tickAcc - ticks);

    Write32(info + 4, (uint32_t)ticks);
    PPC_ORIGINAL(EffectManagerCalc);
    Write32(info + 4, frames);
}
