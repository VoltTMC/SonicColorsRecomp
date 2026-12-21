// Dash panel log (SCR_DASH_DIAG=1). Aquarium Park Act 4: on an auto-run section, a row of dash
// panels leaves Sonic stuck above 30 FPS. Logs the launches, the panel contacts and Sonic's
// motion after a launch so a 30 FPS run and a faster one can be compared. Changes nothing.
//
// CObjDashPanel (SNCP8P, TU 0x800ACC1C..0x800AD88C):
//   fn_800AD090  message handler (r3 panel, r4 msg): 0x9000 is a collision contact
//   fn_800AD624  contact (r3 panel, r4 msg, msg +8 other id). Objects touched last step are
//                in panel +0xDC (2 slots), this step's in +0xD4; a new contact sends message
//                0x6001 (fn_80079924: +0x14 position, +0x20 velocity = panel direction x speed
//                (+0x98), +0x2C out-of-control time (+0x9C), +0x3C flag, +0x40 handled).
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

bool Diag()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_DASH_DIAG");
        return v && v[0] && v[0] != '0';
    }();
    return on;
}

bool IsGuestEa(uint32_t ea)
{
    const uint32_t top = ea >> 28;
    return ea && (top == 0x8 || top == 0x9);
}

float F(uint32_t a)
{
    const uint32_t u = Read32(a);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

double s_traceUntil = -1e9;
double s_lastBodyLog = -1e9;

void LogBody(const char* tag, uint32_t body)
{
    if (!IsGuestEa(body)) return;
    LOG_INFO("dash-{}: t={:.4f} dt={:.5f} pos=({:.1f},{:.1f},{:.1f}) vel=({:.1f},{:.1f},{:.1f})", tag,
             Perf_GuestSimSeconds(), Perf_CurrentGuestDt(), F(body + 0x58), F(body + 0x5C), F(body + 0x60),
             F(body + 0xC), F(body + 0x10), F(body + 0x14));
}

}  // namespace

uint32_t BigChaser_PlayerBody();
bool DashDiag_Tracing();

// True for 3 s of game time after a dash panel launch (SCR_DASH_DIAG): other hooks log then.
bool DashDiag_Tracing()
{
    return Diag() && Perf_GuestSimSeconds() < s_traceUntil;
}

// From the SendMessage override (bigchaser_60.cpp): every message in the game.
void DashDiag_OnSend(uint32_t msg, uint32_t to, uint32_t lr, uint32_t body)
{
    if (!Diag()) return;
    const double now = Perf_GuestSimSeconds();
    const uint32_t id = Read32(msg + 4);
    if (id == 0x6001)
    {
        s_traceUntil = now + 3.0;
        LOG_INFO("dash-launch: t={:.4f} dt={:.5f} to={:#x} lr={:08x} at=({:.1f},{:.1f},{:.1f}) "
                 "vel=({:.1f},{:.1f},{:.1f}) ooc={:.3f} flag={}",
                 now, Perf_CurrentGuestDt(), to, lr, F(msg + 0x14), F(msg + 0x18), F(msg + 0x1C), F(msg + 0x20),
                 F(msg + 0x24), F(msg + 0x28), F(msg + 0x2C), Read32(msg + 0x3C));
        LogBody("sonic", body);
        return;
    }
    // Messages while a launch is being traced (each sender/id/target once per 0.05 s).
    if (now < s_traceUntil)
    {
        static double seenT[64];
        static uint64_t seenK[64];
        const uint64_t key = ((uint64_t)lr << 32) ^ ((uint64_t)id << 12) ^ to;
        const int slot = (int)((key * 0x9E3779B97F4A7C15ull) >> 58);
        if (seenK[slot] != key || now - seenT[slot] > 0.05)
        {
            seenK[slot] = key;
            seenT[slot] = now;
            LOG_INFO("dash-msg: t={:.4f} id={:#x} to={:#x} lr={:08x}", now, id, to, lr);
        }
    }
    // About once a step: Sonic's motion while a launch is being traced.
    if (now < s_traceUntil && now - s_lastBodyLog >= 1.0 / 240.0)
    {
        s_lastBodyLog = now;
        LogBody("sonic", body);
    }
}

// fn_800AD624: r3 panel, r4 contact message (+8 other id). Logs the contact and whether it was
// new (launch) or already touching.
PPC_OVERRIDE(DashPanelContact)
{
    if (!Diag())
    {
        PPC_ORIGINAL(DashPanelContact);
        return;
    }
    const uint32_t panel = ctx.r[3];
    const uint32_t other = IsGuestEa(ctx.r[4]) ? Read32(ctx.r[4] + 8) : 0;
    const uint32_t d0 = Read32(panel + 0xD4), d1 = Read32(panel + 0xD8);
    const uint32_t p0 = Read32(panel + 0xDC), p1 = Read32(panel + 0xE0);
    PPC_ORIGINAL(DashPanelContact);
    LOG_INFO("dash-contact: t={:.4f} panel={:08x} other={:#x} last=[{:#x},{:#x}] now=[{:#x},{:#x}]->[{:#x},{:#x}] "
             "speed={:.0f} ooc={:.3f} pos=({:.1f},{:.1f},{:.1f})",
             Perf_GuestSimSeconds(), panel, other, p0, p1, d0, d1, Read32(panel + 0xD4), Read32(panel + 0xD8),
             F(panel + 0x98), F(panel + 0x9C), F(panel + 0x44), F(panel + 0x48), F(panel + 0x4C));
}

// fn_80052E7C: (r3 body, r4 vec) set the body position. While a launch is traced, log each move of
// Sonic's body by more than 5 units, with the caller and two frames above it.
PPC_OVERRIDE(BodySetPosition)
{
    const uint32_t body = ctx.r[3];
    if (!DashDiag_Tracing() || body != BigChaser_PlayerBody() || !IsGuestEa(ctx.r[4]))
    {
        PPC_ORIGINAL(BodySetPosition);
        return;
    }
    const float ox = F(body + 0x58), oy = F(body + 0x5C), oz = F(body + 0x60);
    const float nx = F(ctx.r[4]), ny = F(ctx.r[4] + 4), nz = F(ctx.r[4] + 8);
    const uint32_t lr = (uint32_t)ctx.lr;
    const uint32_t sp1 = Read32(ctx.r[1]);
    const uint32_t lr2 = IsGuestEa(sp1) ? Read32(sp1 + 4) : 0;
    const uint32_t sp2 = IsGuestEa(sp1) ? Read32(sp1) : 0;
    const uint32_t lr3 = IsGuestEa(sp2) ? Read32(sp2 + 4) : 0;
    PPC_ORIGINAL(BodySetPosition);
    const float dx = nx - ox, dy = ny - oy, dz = nz - oz;
    if (dx * dx + dy * dy + dz * dz > 25.0f)
        LOG_INFO("dash-setpos: t={:.4f} lr={:08x} {:08x} {:08x} ({:.1f},{:.1f},{:.1f})->({:.1f},{:.1f},{:.1f})",
                 Perf_GuestSimSeconds(), lr, lr2, lr3, ox, oy, oz, nx, ny, nz);
}

// EventPathHolding (SNCP8P, base TU 0x800AFA18): a box trigger (half sizes +0x94/+0x98/+0x9C,
// offset +0xB8, pose +0x44/+0x50). On contact begin (fn_800AFF28) it asks Sonic's velocity and,
// if it points through the box's front, sends 0x6011(1): Sonic ray-casts for a path and locks to
// it (fn_800CDC34 sets player flag 0x80; the path posture then sets his position on the path).
// On contact end (fn_800B0090) it sends 0x6011(0) to let go. Logged with SCR_DASH_DIAG.
namespace {

void LogHold(const char* tag, uint32_t self)
{
    const uint32_t body = BigChaser_PlayerBody();
    LOG_INFO("dash-hold-{}: t={:.4f} dt={:.5f} obj={:08x} flags={:#x} pos=({:.1f},{:.1f},{:.1f}) "
             "rot=({:.3f},{:.3f},{:.3f},{:.3f}) half=({:.1f},{:.1f},{:.1f}) off=({:.1f},{:.1f},{:.1f}) "
             "sonic=({:.1f},{:.1f},{:.1f}) vel=({:.1f},{:.1f},{:.1f})",
             tag, Perf_GuestSimSeconds(), Perf_CurrentGuestDt(), self, Read32(self + 0xDC), F(self + 0x44),
             F(self + 0x48), F(self + 0x4C), F(self + 0x50), F(self + 0x54), F(self + 0x58), F(self + 0x5C),
             F(self + 0x94), F(self + 0x98), F(self + 0x9C), F(self + 0xB8), F(self + 0xBC), F(self + 0xC0),
             body ? F(body + 0x58) : 0.f, body ? F(body + 0x5C) : 0.f, body ? F(body + 0x60) : 0.f,
             body ? F(body + 0xC) : 0.f, body ? F(body + 0x10) : 0.f, body ? F(body + 0x14) : 0.f);
}

}  // namespace

PPC_OVERRIDE(PathHoldContactBegin)
{
    const uint32_t self = ctx.r[3];
    if (Diag() && IsGuestEa(self)) LogHold("begin", self);
    PPC_ORIGINAL(PathHoldContactBegin);
    if (Diag() && IsGuestEa(self)) LOG_INFO("dash-hold-begin: flags after={:#x}", Read32(self + 0xDC));
}

PPC_OVERRIDE(PathHoldContactEnd)
{
    const uint32_t self = ctx.r[3];
    if (Diag() && IsGuestEa(self)) LogHold("end", self);
    PPC_ORIGINAL(PathHoldContactEnd);
    if (Diag() && IsGuestEa(self)) LOG_INFO("dash-hold-end: flags after={:#x}", Read32(self + 0xDC));
}

// fn_800CDC34: (r4 player, r5 message 0x6011, +0x12 1 hold / 0 let go).
PPC_OVERRIDE(PlayerPathHoldMsg)
{
    const uint32_t on = IsGuestEa(ctx.r[5]) ? Read8(ctx.r[5] + 0x12) : 0xFF;
    const uint32_t lr = (uint32_t)ctx.lr;
    PPC_ORIGINAL(PlayerPathHoldMsg);
    if (Diag())
    {
        const uint32_t body = BigChaser_PlayerBody();
        LOG_INFO("dash-hold-player: t={:.4f} on={} lr={:08x} sonic=({:.1f},{:.1f},{:.1f})", Perf_GuestSimSeconds(), on,
                 lr, body ? F(body + 0x58) : 0.f, body ? F(body + 0x5C) : 0.f, body ? F(body + 0x60) : 0.f);
    }
}


// fn_8004C328: path advance of a held step (r3 out velocity, r4 posture, r5 prm, r6 path,
// r7 {+0 vel, +4 pos, +8 .., +0xC .., +0x10 flag out}, f1 dt). The flag is set when the path
// move (path vtable +0x18) fails, e.g. at a path end; the caller (fn_8004BB78) then looks for a
// path again with fn_800B0800. Logged while a dash panel launch is traced.
PPC_OVERRIDE(PathAdvance)
{
    if (!DashDiag_Tracing())
    {
        PPC_ORIGINAL(PathAdvance);
        return;
    }
    const uint32_t r7 = ctx.r[7], path = ctx.r[6];
    const float dt = (float)ctx.f[1].f64;
    PPC_ORIGINAL(PathAdvance);
    LOG_INFO("dash-advance: t={:.4f} dt={:.5f} path={:08x} flag={}", Perf_GuestSimSeconds(), dt, path,
             IsGuestEa(r7) ? Read8(r7 + 0x10) : 0xFF);
}

// fn_800B0800: (r3 path holder, r4 position, f1 ray length, f2, r5) ray-cast for a path to hold.
PPC_OVERRIDE(PathAcquire)
{
    if (!DashDiag_Tracing())
    {
        PPC_ORIGINAL(PathAcquire);
        return;
    }
    const uint32_t lr = (uint32_t)ctx.lr, pos = ctx.r[4], r5 = ctx.r[5];
    const float len = (float)ctx.f[1].f64;
    const float px = F(pos), py = F(pos + 4), pz = F(pos + 8);
    PPC_ORIGINAL(PathAcquire);
    LOG_INFO("dash-acquire: t={:.4f} lr={:08x} len={:.1f} r5={} at=({:.1f},{:.1f},{:.1f}) -> {}", Perf_GuestSimSeconds(),
             lr, len, r5, px, py, pz, ctx.r[3]);
}
