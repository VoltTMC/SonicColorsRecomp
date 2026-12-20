// Path lateral correction above 30 FPS (Aquarium Park Act 1 opening loop fling).
//
// fn_80187880 keeps a body within a shrinking band around its path (ForcePath, the dash-panel
// path state, spiral pipes, warp holes: five callers, all pass their update dt in f1). When the
// body is outside the band it
//   - moves the body back by the excess e (as a velocity e / dt applied for dt), and
//   - replaces the body's lateral velocity with that same e / dt, toward the path.
// At 30 FPS that lateral speed is e * 30 and the next step moves the body about e back, which
// friction settles. At 240 FPS it is e * 240: the next step carries the body e past the path,
// the correction flips the speed, and the swing grows each step until Sonic leaves the loop
// (SCR_AP1_DIAG logs, 2026-12-19: lateral velocity alternating ±370 → ±1140 in 22 steps at
// the top of the stg510 opening loop, then the body goes airborne).
//
// Fix: when the step is shorter than 1/30 s, run the correction with dt = 1/30. The position
// change is still exactly e (e / dt' * dt'), the lateral speed is the 30 FPS one (e * 30), and
// the band's timer (prm +8, which the function advances by its dt) is pre-adjusted so it still
// advances by the real dt. At 30 FPS and below nothing changes.
// SCR_PATH_CORRECT_30=0 disables it.
//
// Not for the Cyan Laser on a path (CPosturePhantomLaser, call at 0x80284344): there the
// function only replaces the lateral velocity (no position move), and the laser needs that
// e / dt to bend onto its path every step. With dt = 1/30 at 120 FPS the pull is a quarter, the
// laser drifts off the curve and its flight ends early (Planet Wisp Act 4: the laser stops
// short of the dash panel). The laser keeps the real dt.
#include "../game_addrs.h"
#include "../kernel/memory.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

bool Enabled()
{
    static int c = -1;
    if (c < 0)
    {
        const char* v = std::getenv("SCR_PATH_CORRECT_30");
        c = (v && v[0] == '0') ? 0 : 1;
    }
    return c != 0;
}

bool IsGuestEa(uint32_t ea)
{
    const uint32_t top = ea >> 28;
    return ea && (top == 0x8 || top == 0x9);
}

float ReadF32(uint32_t a)
{
    uint32_t u = Read32(a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

void WriteF32(uint32_t a, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    Write32(a, u);
}

constexpr float kRefDt = 1.0f / 30.0f;

// Return address of the laser posture's call (fn_80283E94, bl at 0x80284344).
constexpr uint32_t kLaserPostureLr = 0x80284348;

}  // namespace

// r3 owner, r4 body, r5 path, r6 prm {+0 T, +4 band, +8 t}, r7 flag, f1 dt
PPC_OVERRIDE(PathLateralCorrect)
{
    const uint32_t prm = ctx.r[6];
    const float dt = (float)ctx.f[1].f64;
    if (!Enabled() || !IsGuestEa(prm) || !(dt > 0.0f) || dt >= kRefDt * 0.999f ||
        ctx.lr == kLaserPostureLr)
    {
        PPC_ORIGINAL(PathLateralCorrect);
        return;
    }
    // The function does t += dt first; leave it at t + real dt.
    const float t = ReadF32(prm + 8);
    WriteF32(prm + 8, t + dt - kRefDt);
    ctx.f[1].f64 = (double)kRefDt;
    PPC_ORIGINAL(PathLateralCorrect);
    WriteF32(prm + 8, t + dt);
}
