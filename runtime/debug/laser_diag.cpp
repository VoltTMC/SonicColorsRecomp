// Cyan Laser flight log (SCR_LASER_DIAG=1). Logs every laser step so a run at 30 FPS and one
// above it can be compared where the flight ends (Planet Wisp Act 4: the laser stops short of
// the dash panel above 30 FPS). Changes nothing in the game.
//
//   fn_80162210  CStatePhantomLaser flight update (r3 state, r4 player context, f1 dt).
//                Ends the laser when |ctx->+0x28->+0x88 +0xC| <= 0.1, or, with state +0x34
//                bit 8, when the timer at state +0x2C (counted down by dt) reaches 0.
//   fn_80283E94  laser posture (r3 posture owner, r4 body, f1 dt): moves the body along its
//                velocity (or its path), ray-casts the move, reflects off walls, stops on a
//                surface whose hit flags have bit 0x20.
//   fn_8004ABC4  ray cast (r4 hit out: +0 point, +0x1C flags, +0x20 distance); logged only
//                for the two casts the laser posture makes.
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>

void LaserCancel_OnMessage(uint32_t id, uint32_t sub, bool begin);
void LaserCancel_AfterPosture(PPCContext& ctx, uint8_t* base);
void BigChaserDiag_OnPlayerState(uint32_t pctx, uint32_t id, uint32_t lr);

bool LaserDiag_Enabled()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_LASER_DIAG");
        return v && v[0] && v[0] != '0';
    }();
    return on;
}

namespace {

constexpr uint32_t kPostureCast1Lr = 0x80284078;
constexpr uint32_t kPostureCast2Lr = 0x802843B8;

bool IsGuestEa(uint32_t ea)
{
    const uint32_t top = ea >> 28;
    return ea && (top == 0x8 || top == 0x9);
}

float F(uint32_t a)
{
    uint32_t u = Read32(a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

struct V3
{
    float x = 0, y = 0, z = 0;
    float Len() const { return std::sqrt(x * x + y * y + z * z); }
};

V3 Vec(uint32_t a)
{
    V3 v;
    if (IsGuestEa(a)) { v.x = F(a); v.y = F(a + 4); v.z = F(a + 8); }
    return v;
}

// Speed vector the flight update tests: player ctx +0x28 → +0x88, +0xC.
V3 EndCheckVec(uint32_t pctx)
{
    if (!IsGuestEa(pctx)) return {};
    const uint32_t a = Read32(pctx + 0x28);
    if (!IsGuestEa(a)) return {};
    const uint32_t b = Read32(a + 0x88);
    return IsGuestEa(b) ? Vec(b + 0xC) : V3{};
}

// Game time of the last laser posture step: the generic hooks below log only within 0.5 s.
double s_lastLaserT = -1e9;

bool NearLaser()
{
    return LaserDiag_Enabled() && Perf_GuestSimSeconds() - s_lastLaserT < 0.5;
}

}  // namespace

// r3 state, r4 player ctx, r5 message (+4 id)
PPC_OVERRIDE(LaserStateMessage)
{
    const uint32_t st = ctx.r[3];
    const uint32_t msg = ctx.r[5];
    const uint32_t id = IsGuestEa(msg) ? Read32(msg + 4) : 0;
    const uint32_t sub = IsGuestEa(st) ? Read32(st + 0x10) : 0;
    const uint32_t lr = (uint32_t)ctx.lr;
    LaserCancel_OnMessage(id, sub, true);
    PPC_ORIGINAL(LaserStateMessage);
    LaserCancel_OnMessage(id, sub, false);
    if (!LaserDiag_Enabled())
        return;
    // Every step brings many common messages; log only the ones the laser acts on.
    if (id == 0x6023 || id == 0x600E || id == 0x6022 || id == 0x506C || id == 0x501A ||
        id == 0x5067 || id == 0x501C)  // prism reflects are logged by laser_prism_60.cpp
        LOG_INFO("laser-msg: t={:.4f} id={:04x} msg={:08x} vt={:08x} sub={} lr={:08x} r3={}",
                 Perf_GuestSimSeconds(), id, msg, IsGuestEa(msg) ? Read32(msg) : 0, sub, lr, ctx.r[3]);
}

// r3 player ctx, r4 state id
PPC_OVERRIDE(PlayerChangeState)
{
    BigChaserDiag_OnPlayerState(ctx.r[3], ctx.r[4], (uint32_t)ctx.lr);
    if (NearLaser())
        LOG_INFO("laser-chstate: t={:.4f} id={:#x} lr={:08x}", Perf_GuestSimSeconds(), ctx.r[4],
                 (uint32_t)ctx.lr);
    PPC_ORIGINAL(PlayerChangeState);
}

// r3 body, r4 vec
PPC_OVERRIDE(BodySetVelocity)
{
    if (NearLaser() && IsGuestEa(ctx.r[4]))
    {
        const V3 v = Vec(ctx.r[4]);
        const V3 old = Vec(ctx.r[3] + 0xC);
        if (v.Len() < 1.0f && old.Len() >= 1.0f)
            LOG_INFO("laser-zerovel: t={:.4f} |v| {:.1f} -> {:.2f} lr={:08x}", Perf_GuestSimSeconds(),
                     old.Len(), v.Len(), (uint32_t)ctx.lr);
    }
    PPC_ORIGINAL(BodySetVelocity);
}

PPC_OVERRIDE(LaserFlightUpdate)
{
    if (!LaserDiag_Enabled())
    {
        PPC_ORIGINAL(LaserFlightUpdate);
        return;
    }
    const uint32_t st = ctx.r[3];
    const uint32_t pctx = ctx.r[4];
    const float dt = (float)ctx.f[1].f64;
    const float timer0 = F(st + 0x2C);
    const uint32_t flags = Read32(st + 0x34);
    const V3 sv = EndCheckVec(pctx);
    PPC_ORIGINAL(LaserFlightUpdate);
    LOG_INFO("laser-flight: t={:.4f} dt={:.4f} timer={:.4f}->{:.4f} flags34={:08x} flagsC={:08x} "
             "endvec=({:.2f},{:.2f},{:.2f}) |{:.3f}| sub={} r3={}",
             Perf_GuestSimSeconds(), dt, timer0, F(st + 0x2C), flags, Read32(st + 0xC), sv.x, sv.y,
             sv.z, sv.Len(), Read32(st + 0x10), ctx.r[3]);
}

PPC_OVERRIDE(LaserPostureUpdate)
{
    if (!LaserDiag_Enabled())
    {
        PPC_ORIGINAL(LaserPostureUpdate);
        s_lastLaserT = Perf_GuestSimSeconds();
        LaserCancel_AfterPosture(ctx, base);
        return;
    }
    const uint32_t body = ctx.r[4];
    const float dt = (float)ctx.f[1].f64;
    const V3 p0 = Vec(body + 0x58);
    const V3 v0 = Vec(body + 0xC);
    PPC_ORIGINAL(LaserPostureUpdate);
    s_lastLaserT = Perf_GuestSimSeconds();
    LaserCancel_AfterPosture(ctx, base);
    const V3 p1 = Vec(body + 0x58);
    const V3 v1 = Vec(body + 0xC);
    const float moved = V3{p1.x - p0.x, p1.y - p0.y, p1.z - p0.z}.Len();
    LOG_INFO("laser-posture: t={:.4f} dt={:.4f} pos=({:.1f},{:.1f},{:.1f})->({:.1f},{:.1f},{:.1f}) "
             "moved={:.3f} (v*dt={:.3f}) vel=({:.1f},{:.1f},{:.1f})->({:.1f},{:.1f},{:.1f}) "
             "|v|={:.2f}->{:.2f}",
             Perf_GuestSimSeconds(), dt, p0.x, p0.y, p0.z, p1.x, p1.y, p1.z, moved, v0.Len() * dt,
             v0.x, v0.y, v0.z, v1.x, v1.y, v1.z, v0.Len(), v1.Len());
}

// r3 owner, r4 hit out, r5 from, r6 to, r7 mask
PPC_OVERRIDE(PlayerRayCast)
{
    const uint32_t lr = (uint32_t)ctx.lr;
    if (!LaserDiag_Enabled() || (lr != kPostureCast1Lr && lr != kPostureCast2Lr))
    {
        PPC_ORIGINAL(PlayerRayCast);
        return;
    }
    const uint32_t hit = ctx.r[4];
    const V3 from = Vec(ctx.r[5]);
    const V3 to = Vec(ctx.r[6]);
    PPC_ORIGINAL(PlayerRayCast);
    if (ctx.r[3] == 0)
        return;
    const V3 hp = Vec(hit);
    LOG_INFO("laser-cast{}: hit ({:.1f},{:.1f},{:.1f})->({:.1f},{:.1f},{:.1f}) at ({:.1f},{:.1f},{:.1f}) "
             "flags={:08x} dist={:.3f}{}",
             lr == kPostureCast1Lr ? 1 : 2, from.x, from.y, from.z, to.x, to.y, to.z, hp.x, hp.y,
             hp.z, Read32(hit + 0x1C), F(hit + 0x20),
             (lr == kPostureCast1Lr && (Read32(hit + 0x1C) & 0x20)) ? " STOP" : "");
}
