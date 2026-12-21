// Launch arcs above 30 FPS (rainbow rings, dash rings, springs: message 0x6004).
// Asteroid Coaster Act 6: some rainbow rings throw Sonic onto another coaster; above 30 FPS he
// flies slightly over it and misses the ride.
//
// How a launch works (SNCP8P):
//   - The ring (fn_800B64A4) builds message 0x6004 (fn_80079CB8): +0x14 position, +0x20 velocity
//     (direction x FirstSpeed), +0x2C out-of-control time, +0x30 keep-velocity time
//     (KeepVelocityDistance / FirstSpeed), +0x34 kind, +0x38 handled.
//   - Every player state handles it with fn_800CE13C (vtable slot 0x68 of all 74 state tables):
//     position and velocity are set, the jump state is entered and, for a keep time > 0,
//     fn_80054EC4 sets body +0x2EA0 = time and flag 0x20 in body +0x2DD4.
//   - Air posture step: fn_8005448C(body, dt) first changes the velocity, then fn_8004BAE8 moves
//     Sonic by it. While flag 0x20 is set there is no gravity (straight flight); the body update
//     counts the keep time down by dt and clears the flag. On the next step fn_8005448C applies
//     gravity only for the part of the step after the keep time ended, so the straight part is
//     the same length at every step rate.
//   - Afterwards it is semi-implicit Euler (v += a dt, then x += v dt). That arc is the exact
//     parabola started with velocity v0 + a dt / 2 (plus a fixed offset under a dt^2 / 8), so it
//     depends on the step: at 30 FPS Sonic falls a dt / 2 x t further behind the exact arc than at
//     a short step. The sets were placed for 30 FPS; above it the arc is higher and longer
//     (about 2.5% of the fall height after 1 s at 144 FPS), enough to fly over the coaster.
//
// Fix (step shorter than 1/30 s): on the first step with gravity after a 0x6004 launch (after the
// keep time when there is one), once fn_8005448C has run, add a x (1/30 - dt) / 2 to the
// velocity, where a is the acceleration it applied this step (body +0x150: gravity plus other
// forces, cleared by fn_8005388C after the move). The arc from there is the one 30 FPS flies.
// Only launches by message 0x6004 are changed; ordinary jumps and falls are not. When gravity
// runs the other way (flag bit 0 set and bit 7 clear: along -body +0x168), nothing is added.
// SCR_LAUNCH_ARC_30=0 disables; SCR_LAUNCH_DIAG=1 logs the launch and 2 s of the flight.
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

constexpr float kRefDt = 1.0f / 30.0f;
constexpr double kArmSlackSeconds = 0.5;  // gravity must start within keep time + this
constexpr double kTraceSeconds = 2.0;

constexpr uint32_t kBodyVel = 0xC;
constexpr uint32_t kBodyPos = 0x58;
constexpr uint32_t kBodyAccel = 0x150;
constexpr uint32_t kBodyFlags = 0x2DD4;
constexpr uint32_t kBodyKeepTime = 0x2EA0;
constexpr uint32_t kFlagKeepVelocity = 0x20;

bool EnvFlag(const char* name, bool def)
{
    const char* v = std::getenv(name);
    if (!v || !v[0]) return def;
    return v[0] != '0';
}

bool Enabled()
{
    static const bool on = EnvFlag("SCR_LAUNCH_ARC_30", true);
    return on;
}

bool Diag()
{
    static const bool on = EnvFlag("SCR_LAUNCH_DIAG", false);
    return on;
}

bool IsGuestEa(uint32_t ea)
{
    const uint32_t top = ea >> 28;
    return ea && (top == 0x8 || top == 0x9);
}

float ReadF32(uint32_t a)
{
    const uint32_t u = Read32(a);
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

struct V3
{
    float x = 0, y = 0, z = 0;
};

V3 Vec(uint32_t a)
{
    return { ReadF32(a), ReadF32(a + 4), ReadF32(a + 8) };
}

struct Armed
{
    bool active = false;
    uint32_t body = 0;
    double time = 0.0;
    double keep = 0.0;
};
Armed s_arm;

struct Trace
{
    uint32_t body = 0;
    double until = -1.0;
};
Trace s_trace;

}  // namespace

// fn_800CE13C: r3 state, r4 player context, r5 message 0x6004. Returns 1 in r3.
PPC_OVERRIDE(PlayerLaunchMessage)
{
    const uint32_t pctx = ctx.r[4];
    const uint32_t msg = ctx.r[5];
    PPC_ORIGINAL(PlayerLaunchMessage);
    if (!IsGuestEa(msg) || !IsGuestEa(pctx) || Read8(msg + 0x38) == 0)
        return;  // ignored (the sender is on the player's ignore list)
    const uint32_t owner = Read32(pctx + 0x28);
    const uint32_t body = IsGuestEa(owner) ? Read32(owner + 0x84) : 0;
    if (!IsGuestEa(body))
        return;
    const double now = Perf_GuestSimSeconds();
    const float keep = ReadF32(msg + 0x30);
    s_arm.active = true;
    s_arm.body = body;
    s_arm.time = now;
    s_arm.keep = keep > 0.0f ? keep : 0.0;
    if (Diag())
    {
        const V3 p = Vec(msg + 0x14), v = Vec(msg + 0x20);
        s_trace.body = body;
        s_trace.until = now + s_arm.keep + kTraceSeconds;
        LOG_INFO("launch: t={:.4f} dt={:.4f} sender={:08x} kind={} pos=({:.1f},{:.1f},{:.1f}) "
                 "vel=({:.1f},{:.1f},{:.1f}) ooc={:.3f} keep={:.4f} body={:08x}",
                 now, Perf_CurrentGuestDt(), Read32(msg + 0x8), Read32(msg + 0x34), p.x, p.y, p.z,
                 v.x, v.y, v.z, ReadF32(msg + 0x2C), keep, body);
    }
}

// fn_8005448C: r3 body, f1 dt, f2 turn rate. Gravity and air turning for this step.
PPC_OVERRIDE(BodyAirGravity)
{
    const uint32_t body = ctx.r[3];
    const float dt = (float)ctx.f[1].f64;
    const bool armed = s_arm.active && body == s_arm.body;
    const bool tracing = Diag() && body == s_trace.body;
    if (!armed && !tracing)
    {
        PPC_ORIGINAL(BodyAirGravity);
        return;
    }
    const uint32_t flags = Read32(body + kBodyFlags);
    const float keepLeft = ReadF32(body + kBodyKeepTime);
    const V3 v0 = Vec(body + kBodyVel);
    PPC_ORIGINAL(BodyAirGravity);
    const double now = Perf_GuestSimSeconds();

    const char* what = "";
    V3 add;
    if (armed)
    {
        if (now - s_arm.time > s_arm.keep + kArmSlackSeconds)
        {
            s_arm.active = false;
            what = " expired";
        }
        else if (!(flags & kFlagKeepVelocity))
        {
            // First step with gravity after the launch.
            s_arm.active = false;
            const bool alongNormal = (flags & 1u) && !(flags & 0x80u);
            if (!Enabled() || !(dt > 0.0f) || dt >= kRefDt * 0.999f)
                what = " start";
            else if (alongNormal)
                what = " start(skip: gravity along body+0x168)";
            else
            {
                const V3 a = Vec(body + kBodyAccel);
                const float k = 0.5f * (kRefDt - dt);
                add = { a.x * k, a.y * k, a.z * k };
                WriteF32(body + kBodyVel + 0, ReadF32(body + kBodyVel + 0) + add.x);
                WriteF32(body + kBodyVel + 4, ReadF32(body + kBodyVel + 4) + add.y);
                WriteF32(body + kBodyVel + 8, ReadF32(body + kBodyVel + 8) + add.z);
                what = " start+arc30";
            }
        }
    }

    if (tracing)
    {
        if (now > s_trace.until)
        {
            s_trace.until = -1.0;
            s_trace.body = 0;
            return;
        }
        const V3 p = Vec(body + kBodyPos), v1 = Vec(body + kBodyVel), a = Vec(body + kBodyAccel);
        LOG_INFO("launch-step: t={:.4f} dt={:.4f} flags={:08x} keep={:.4f} pos=({:.1f},{:.1f},{:.1f}) "
                 "vel=({:.1f},{:.1f},{:.1f})->({:.1f},{:.1f},{:.1f}) acc=({:.1f},{:.1f},{:.1f}) "
                 "add=({:.2f},{:.2f},{:.2f}){}",
                 now, dt, flags, keepLeft, p.x, p.y, p.z, v0.x, v0.y, v0.z, v1.x, v1.y, v1.z, a.x, a.y,
                 a.z, add.x, add.y, add.z, what);
    }
}
