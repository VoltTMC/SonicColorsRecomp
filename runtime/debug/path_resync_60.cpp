// Path re-sync search range above 30 FPS (Aquarium Park Act 4: Sonic stuck in the vertical
// tube after the last dash panel, snapped back up about every 0.075 s).
//
// While Sonic is held on a path (rails, path-hold volumes, the dash-panel path state), each step
// ends with fn_8004C03C (r4 body, r5 path follower, f1 path distance before the step, f2 after
// the advance). It moves the follower to the path point nearest the body, searching only within
// max(|f1 - f2|, 1) of the current distance; the posture then puts the body on that point.
// f1 and f2 are used for nothing else.
//
// The tube's EventPathHolding plane locks Sonic onto the path at a distance about 20 units
// behind him (SCR_DASH_DIAG, 2026-12-21: distance 3460.8 at both frame rates, Sonic 20 units
// further down). At 30 FPS the search range is one step of movement, about 16 units, so the
// first locked step all but closes the gap and Sonic slides on down. At 480 FPS it is 1 unit:
// the body is put 19 units back up on the stale point, which lifts him out of the plane, the
// plane lets go, he falls into it again, and so on.
//
// A first fix gave the search the 30 FPS step's range (|f1 - f2| * (1/30) / dt). That removed
// the 19-unit snap but still left Sonic about 3 units back after the first held step (advance 1
// + search 16 against a gap of 20), so he left the plane the way he came in, the plane let go
// (it only lets go when he leaves through its entry side), and the lock reset him again.
//
// Fix: when the step is shorter than 1/30 s, let the follower reach as far from its old distance
// as a 30 FPS step does, its advance plus an equal search, 2 * |f1 - f2| * (1/30) / dt: the
// search range is that minus this step's own advance. The first held step then moves Sonic about
// 12 units on (10 at 30 FPS) and he leaves the plane through its far side. The advance itself is
// unchanged. At 30 FPS and below nothing changes. Not for the Cyan Laser posture (call at 0x80284308), which keeps
// its own path handling (see path_correct_60.cpp). SCR_PATH_RESYNC_30=0 disables it;
// SCR_DASH_DIAG=1 logs each re-sync for 3 s after a dash panel launch.
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cstdint>
#include <cstdlib>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr float kRefDt = 1.0f / 30.0f;
constexpr uint32_t kLaserPostureLr = 0x80284310;  // return address of the laser posture's call

bool Enabled()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_PATH_RESYNC_30");
        return !(v && v[0] == '0');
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

// Path follower distance (vtable +0x40, result f1).
bool PathDist(PPCContext& ctx, uint8_t* base, uint32_t path, float& out)
{
    if (!IsGuestEa(path)) return false;
    const uint32_t vt = Read32(path);
    if (!IsGuestEa(vt)) return false;
    const uint32_t fn = Read32(vt + 0x40);
    if (!IsGuestEa(fn)) return false;
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = path;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, fn);
    out = (float)ctx.f[1].f64;
    ctx = saved;
    return true;
}

}  // namespace

bool DashDiag_Tracing();

PPC_OVERRIDE(PathPostureResync)
{
    const uint32_t lr = (uint32_t)ctx.lr;
    const float dt = Perf_CurrentGuestDt();
    const float d0 = (float)ctx.f[1].f64, d1 = (float)ctx.f[2].f64;
    float used = d0;
    if (Enabled() && lr != kLaserPostureLr && dt > 0.0f && dt < kRefDt * 0.999f)
    {
        // Reach of a 30 FPS step from the old distance: its advance plus a search of the same
        // size, 2 * |d1 - d0| * (1/30) / dt; the search here adds what the short advance lacks.
        const float step = d1 - d0;
        const float range = 2.0f * std::fabs(step) * (kRefDt / dt) - std::fabs(step);
        used = d1 - (step < 0.0f ? -range : range);
        ctx.f[1].f64 = (double)used;
    }
    if (!DashDiag_Tracing())
    {
        PPC_ORIGINAL(PathPostureResync);
        return;
    }
    const uint32_t body = ctx.r[4], path = ctx.r[5];
    PPCContext saved = ctx;
    PPC_ORIGINAL(PathPostureResync);
    PPCContext after = ctx;
    float d2 = -1.f;
    PathDist(saved, base, path, d2);
    ctx = after;
    LOG_INFO("dash-resync: t={:.4f} dt={:.5f} lr={:08x} path={:08x} dist {:.2f} -> {:.2f} (advance) -> {:.2f} "
             "(resync, range {:.2f}) body=({:.1f},{:.1f},{:.1f})",
             Perf_GuestSimSeconds(), dt, lr, path, d0, d1, d2, std::max(std::fabs(d1 - used), 1.0f),
             F(body + 0x58), F(body + 0x5C), F(body + 0x60));
}
