// Cyan Laser cancel trigger above 30 FPS (Planet Wisp Act 4 / stg430: after the last group of
// laser diamonds the laser stops short of the dash panel ledge, and Sonic falls).
//
// How the laser ends there (SCR_LASER_DIAG logs, 2026-12-21, stg430):
//   - A cancel trigger sends the laser state message 0x6023. CStatePhantomLaser passes it to the
//     common handler (fn_801060A4), which calls fn_8020B858 → fn_8020B4E8(player, 0.0): the Wisp
//     time left becomes 0.
//   - On the next step the laser posture moves Sonic once more, then the laser state sees no
//     time left, sets the velocity to zero and ends. Sonic falls from there.
// So the laser always flies one step past the point where it touched the trigger. At 30 FPS
// that step is 1/30 s (about 25 units at ~760 units/s) and the trigger is touched up to one
// step late, so Sonic ends 25-50 units past its edge (y ~3906 in the log), high enough for the
// ledge with the dash panel. At 250 FPS the step is ~0.004 s: Sonic ends ~4 units past the
// edge (y ~3877) and falls.
//
// Fix (only when the step is shorter than 1/30 s): the cancel the laser state gets from 0x6023
// is held back (repeats while Sonic is still in the trigger do not restart it) and applied after the laser has flown kFlySeconds of game time past the trigger
// (1/30 s plus half a 30 FPS step, where a 30 FPS run ends on average). The laser posture
// applies it after its move, so the laser state ends the laser in that same step, as at 30 FPS.
// A cancel held for more than 0.25 s (the laser posture stopped running: the laser ended another
// way) is dropped. SCR_LASER_CANCEL_30=0 disables; SCR_LASER_DIAG=1 logs it.
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cstdint>
#include <cstdlib>

bool LaserDiag_Enabled();

namespace {

constexpr uint32_t kMsgLaserCancel = 0x6023;
constexpr uint32_t kCancelFromMsgLr = 0x8020B8EC;  // fn_8020B858's call for a message
constexpr float kRefDt = 1.0f / 30.0f;
constexpr double kFlySeconds = 1.0 / 30.0 + 1.0 / 60.0;
constexpr double kMaxHoldSeconds = 0.25;

bool Enabled()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_LASER_CANCEL_30");
        return !(v && v[0] == '0');
    }();
    return on;
}

bool ShortStep(float dt)
{
    return dt > 0.0f && dt < kRefDt * 0.999f;
}

bool s_inLaserCancelMsg = false;  // inside the laser state's handling of 0x6023 (flight sub-state)

struct Held
{
    bool active = false;
    uint32_t player = 0;
    double time = 0.0;   // f1 the game passed
    double flown = 0.0;  // game time the laser has flown since the trigger
    double heldAt = 0.0;
};
Held s_held;

}  // namespace

void LaserCancel_OnMessage(uint32_t id, uint32_t sub, bool begin)
{
    s_inLaserCancelMsg = begin && id == kMsgLaserCancel && sub == 1;
}

// After the laser posture moved the body this step (r3..f1 of the posture call already used).
void LaserCancel_AfterPosture(PPCContext& ctx, uint8_t* base)
{
    if (!s_held.active)
        return;
    const double now = Perf_GuestSimSeconds();
    if (now - s_held.heldAt > kMaxHoldSeconds)
    {
        s_held.active = false;
        return;
    }
    s_held.flown += Perf_CurrentGuestDt();
    if (s_held.flown < kFlySeconds * 0.999)
        return;
    s_held.active = false;
    if (LaserDiag_Enabled())
        LOG_INFO("laser-cancel: applied t={:.4f} flown={:.4f}", now, s_held.flown);
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = s_held.player;
    ctx.f[1].f64 = s_held.time;
    ctx.f[1].ps1 = s_held.time;
    ctx.lr = 0;
    g_ppcOriginals[(uint32_t)GA::PlayerWispCancel](ctx, base);
    ctx = saved;
}

// r3 player ctx, f1 time left to set
PPC_OVERRIDE(PlayerWispCancel)
{
    if (s_inLaserCancelMsg && (uint32_t)ctx.lr == kCancelFromMsgLr && Enabled() &&
        ShortStep(Perf_CurrentGuestDt()))
    {
        // The trigger re-sends 0x6023 every step Sonic overlaps it: keep the first hold's clock.
        if (s_held.active && Perf_GuestSimSeconds() - s_held.heldAt <= kMaxHoldSeconds)
            return;
        s_held.active = true;
        s_held.player = ctx.r[3];
        s_held.time = ctx.f[1].f64;
        s_held.flown = 0.0;
        s_held.heldAt = Perf_GuestSimSeconds();
        if (LaserDiag_Enabled())
            LOG_INFO("laser-cancel: held t={:.4f} dt={:.4f}", s_held.heldAt, Perf_CurrentGuestDt());
        return;
    }
    PPC_ORIGINAL(PlayerWispCancel);
}
