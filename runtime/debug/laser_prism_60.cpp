// Cyan Laser prism loop above 30 FPS (Tropical Resort Act 4: the laser bounces between two
// prisms forever instead of going on to the goal ring).
//
// How a reflection works (SNCP8P):
//   - The Prism object (CObjPrismInfo, vtable 0x8076AD00) answers the per-frame collide
//     message 0x9000 (fn_80170384) by sending the laser player message 0x601E with its centre
//     and its fixed exit direction.
//   - CStatePhantomLaser handles 0x601E in fn_801629F4. It asks fn_8020DAE0(player, 2, prism)
//     whether that prism is on the player's ignore list; if not, it snaps Sonic to the prism
//     centre, turns his velocity onto the exit direction, and puts the prism on the ignore list
//     with fn_8020DA60(player, 2, prism, 0.1 s).
//   - The ignore list (player context +0x34) has one slot per kind, so kind 2 only remembers
//     the last prism, and fn_8009251C counts its time down by the step dt.
//
// The prism keeps sending 0x601E every step while Sonic overlaps its collision sphere. The
// 0.1 s ignore ends while Sonic is still leaving the sphere; at 30 FPS the first step that can
// see the prism again comes one 1/30 s step later, when Sonic is already out. Above 30 FPS a
// step lands while he is still inside, so the prism catches him again and snaps him back to its
// centre. Because the slot only holds the last prism, a prism the laser passes close to can
// also catch it again after the next prism replaced it in the slot, and the two prisms send
// it back and forth.
//
// Fix (only when the step is shorter than 1/30 s):
//   1. The ignore time a reflection sets is 0.1 s + 2 * (1/30 s - dt), so the same prism can
//      catch Sonic again no sooner than a 30 FPS step could.
//   2. The prism before the last one is ignored for 0.5 s of game time after the last
//      reflection, so two prisms cannot send the laser back and forth.
// At 30 FPS and below nothing changes. SCR_LASER_PRISM_30=0 disables it; SCR_LASER_DIAG=1 logs
// every reflection and every reflection this blocks.
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cstdint>
#include <cstdlib>

namespace {

constexpr uint32_t kKindPrism = 2;               // ignore-list kind the laser uses for prisms
constexpr float kRefDt = 1.0f / 30.0f;
constexpr double kPrevPrismHoldSeconds = 0.5;

bool EnvFlag(const char* name, bool def)
{
    const char* v = std::getenv(name);
    if (!v || !v[0]) return def;
    return v[0] != '0';
}

bool Enabled()
{
    static const bool on = EnvFlag("SCR_LASER_PRISM_30", true);
    return on;
}

bool Diag()
{
    static const bool on = EnvFlag("SCR_LASER_DIAG", false);
    return on;
}

// Above 30 FPS: the step the game is running now is shorter than a 30 FPS step.
bool ShortStep(float dt)
{
    return dt > 0.0f && dt < kRefDt * 0.999f;
}

struct PrismHistory
{
    uint32_t last = 0;    // prism handle of the last reflection
    uint32_t prev = 0;    // prism handle of the reflection before it
    double lastT = -1e9;  // game time of the last reflection
};
PrismHistory s_hist;

}  // namespace

// fn_8020DA60: (r3 player, r4 kind, r5 object handle, f1 seconds) put an object on the
// player's ignore list. Kind 2 is only used by the laser prism reflection (fn_801629F4).
PPC_OVERRIDE(PlayerIgnoreObjSet)
{
    const uint32_t kind = ctx.r[4];
    if (kind != kKindPrism)
    {
        PPC_ORIGINAL(PlayerIgnoreObjSet);
        return;
    }

    const uint32_t prism = ctx.r[5];
    const float dt = Perf_CurrentGuestDt();
    const double now = Perf_GuestSimSeconds();
    const float hold = (float)ctx.f[1].f64;
    float newHold = hold;
    if (Enabled() && ShortStep(dt) && hold > 0.0f)
        newHold = hold + 2.0f * (kRefDt - dt);

    if (Diag())
    {
        LOG_INFO("laser-prism: reflect t={:.4f} dt={:.4f} prism={:08x} last={:08x} prev={:08x} "
                 "since_last={:.4f} hold={:.4f}->{:.4f}",
                 now, dt, prism, s_hist.last, s_hist.prev, now - s_hist.lastT, hold, newHold);
    }

    if (prism != s_hist.last)
    {
        s_hist.prev = s_hist.last;
        s_hist.last = prism;
    }
    s_hist.lastT = now;

    ctx.f[1].f64 = (double)newHold;
    PPC_ORIGINAL(PlayerIgnoreObjSet);
}

// fn_8020DAE0: (r3 player, r4 kind, r5 object handle) → r3 nonzero if that object is on the
// ignore list. The laser reflection skips a prism this returns nonzero for.
PPC_OVERRIDE(PlayerIgnoreObjCheck)
{
    const uint32_t kind = ctx.r[4];
    const uint32_t prism = ctx.r[5];
    if (kind == kKindPrism && prism != 0 && Enabled() && ShortStep(Perf_CurrentGuestDt()) &&
        prism == s_hist.prev && prism != s_hist.last)
    {
        const double since = Perf_GuestSimSeconds() - s_hist.lastT;
        if (since >= 0.0 && since < kPrevPrismHoldSeconds)
        {
            if (Diag())
                LOG_INFO("laser-prism: blocked prism={:08x} (prism before {:08x}) since_last={:.4f}",
                         prism, s_hist.last, since);
            ctx.r[3] = 1u;
            return;
        }
    }
    PPC_ORIGINAL(PlayerIgnoreObjCheck);
}
