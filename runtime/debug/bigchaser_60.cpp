// Big Chaser above 30 FPS (Aquarium Park rail chase robot, enmBigChaser). Above 30 FPS its
// punch hits Sonic on the auto-run section and kills him; at 30 FPS it misses.
//
// Cause: the chase move (fn_801E77E8) reads Sonic's distance along the rail before Sonic has
// moved this step, so it aims at where he was one step ago minus the trailing distance (50).
// At 30 FPS that one step is 1/30 s, and Sonic (about 450 units/s) is 65 units ahead of the
// chaser; at 480 FPS it is about 51. The punch was placed for the 30 FPS gap and only reaches
// him at the shorter one (logged: 30 FPS gap 65.0, no hit; 480 FPS gap 51.2, hit 0.18 s after
// the punch hit box came on).
//
// Fix (step shorter than 1/30 s): during the chase move the trailing distance is raised by
// v x (1/30 - dt), v = Sonic's speed along the rail from the last two moves, so the chaser
// trails as it would at 30 FPS; it is restored afterwards. Mode 2 (no trailing distance) is
// left alone. SCR_BIGCHASER_30=0 disables; SCR_BIGCHASER_DIAG=1 logs the chase (the gap, the
// robot's states, arm attack events, Sonic's state changes) and changes nothing.
//
// Punch hit test (SCR_BIGCHASER_PUNCH30, on by default): with the 30 FPS gap the punch still hit
// above 30 FPS. Its hit box (radius ~14, on from arm event 2/3 until the punch ends) is tested
// once per step; at 30 FPS the fast fist passes Sonic between two tests, at 480 FPS one test
// lands in the brief overlap. That schedule alone still hit: the fist's pose in the step that
// switches the hit box on is about one step further into the swing at 30 FPS (0.04 s ahead), so
// every test saw the fist elsewhere relative to Sonic. Now, above 30 FPS, from the punch warning
// (arm event 0/1) until the hit box goes off, a clock counts the robot's game time in 1/30 s
// marks. The robot keeps updating (and animating) every host step, but the hit box is in the
// physics world only on host steps that cross a mark (kPhase + n/30 after the warning, where
// the 30 FPS run's steps fall in the animation), and it is placed at the fist's pose from the
// previous mark, since a 30 FPS hit test sees the pose of the step before. The closest pose of
// the swing then falls in the step the box goes off and is never tested, as at 30 FPS. (An
// earlier version stepped the whole robot at 30 FPS for that ~1 s, which missed but looked
// choppy; one with marks from the warning itself and the current pose hit.)
// SCR_BIGCHASER_DIAG=1 also logs the fist and Sonic's position
// every step for 4 s after the hit box comes on, every message sent in that time, and Sonic's
// current state id (state machine +0x30) whenever it changes.
//
// CEnemyBigChaser (SNCP8P, TU 0x801E6270..0x801EAAD4), object fields:
//   +0x1B0  path follower Sonic is measured on (vfunc +0x24: distance along the path)
//   +0x1B4  the chaser's own path follower (clone of +0x1B0; +0x1C advance, +0x28 set)
//   +0x1B8  mover, +0x2C chase speed (set data, else 800 units/s)
//   +0x248  mode (set data byte 8), +0x24C Sonic's distance at the last chase move,
//   +0x258  trailing distance (50, 100 while firing the laser), +0x25C attack counter
// Update fn_801E7474 (r3 self, r4 -> {dt}): mover, animation, then the state machine.
// States (fn_800E1948 r4): 0 fly chase (fn_801E8DB0: moves by fn_801E77E8 and calls
// fn_801E81D4, explode, once Sonic is within the trailing distance), 1 fly-in, 2 CHASE_S,
// 3 CHASE_LOOP (fn_801E9058 picks an attack: punch when Sonic is < 150 ahead, else laser),
// 4 punch, 5 laser, 6 ATK_ARM.
// Chase move fn_801E77E8 (r3 self, f1 dt): target = Sonic's distance - trailing distance; the
// chaser moves toward it at speed x dt without passing it, and never trails it by more than 500.
// Arm events fn_801E84D4 (r6 -> event id): 2 punch hit box on, 5 off.
#include "../cpu/ppc_context.h"
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace {

bool Diag()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_BIGCHASER_DIAG");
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

// Calls the float getter at vtable offset `slot` of guest object `obj` (r3 = obj, result f1).
bool VirtualF(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t slot, float& out)
{
    if (!IsGuestEa(obj)) return false;
    const uint32_t vt = Read32(obj);
    if (!IsGuestEa(vt)) return false;
    const uint32_t fn = Read32(vt + slot);
    if (!IsGuestEa(fn)) return false;
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = obj;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, fn);
    out = (float)ctx.f[1].f64;
    ctx = saved;
    return true;
}

constexpr float kRefDt = 1.0f / 30.0f;
constexpr float kMaxSpeed = 4000.0f;  // units/s along the rail

bool Enabled()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_BIGCHASER_30");
        return !(v && v[0] == '0');
    }();
    return on;
}

void WriteF32(uint32_t a, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    Write32(a, u);
}

// Sonic's distance as the last two chase moves read it (object +0x24C), for his speed.
struct Hist
{
    float last = 0.0f, prev = 0.0f, dt = 0.0f;
    double t = -1e9;  // game time of the last move
    int n = 0;
};
std::unordered_map<uint32_t, Hist> s_hist;

bool Punch30()
{
    static const bool on = [] {
        const char* v = std::getenv("SCR_BIGCHASER_PUNCH30");
        return !(v && v[0] == '0');
    }();
    return on;
}

// Arm hit boxes (chaser +0x1A8 / +0x1AC, damage collider objects) while the game has them on.
struct Arm
{
    uint32_t self = 0;
    bool on = false;      // what the game asked for
    bool inWorld = false; // what we last applied
    double t0 = 0.0;      // game time it was switched on
    long lastK = -1;      // last 1/30 s mark a test ran at
};
std::unordered_map<uint32_t, Arm> s_arms;

// A 30 FPS clock for the punch, from the warning until its hit box goes off. The robot keeps
// updating every host step; only its hit box is tested at the clock's marks.
struct Step30
{
    bool active = false;
    bool mark = true;     // this host step crossed a 1/30 s mark of the clock
    double elapsed = 0.0; // robot game time since the warning
    long lastK = -1;      // last mark crossed
    double until = 0.0;   // safety end
    // Fist pose (bone matrix, 3x4) at the last mark, per arm, and whether it is set.
    uint32_t pose[2][12] = {};
    bool hasPose[2] = { false, false };
};

// The 30 FPS steps fall this far after the warning event in the robot's animation: from a
// 30 FPS run (warning, event 6 and hit box on 7 and 25 steps apart, 0.2495 s and 0.8344 s at
// 300 FPS), between 0.016 and 0.033 s; the fist's pose in the hit box's first step matches the
// high-rate pose about 0.03 s after the box came on.
constexpr double kPhase = 0.025;
std::unordered_map<uint32_t, Step30> s_step;
double s_traceUntil = -1e9;

// fn_80115330 original (r3 collider, r4 flag): adds/removes its shapes from the physics world.
void ApplyArm(PPCContext& ctx, uint8_t* base, uint32_t collider, bool on)
{
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = collider;
    ctx.r[4] = on ? 1u : 0u;
    ctx.lr = 0;
    PPC_ORIGINAL(DamageColliderEnable);
    ctx = saved;
}

// Sonic's body: player context +0x28 -> +0x84 (position +0x58, velocity +0xC). The context is
// taken from the player's state changes.
uint32_t s_playerCtx = 0;

uint32_t PlayerBody()
{
    if (!IsGuestEa(s_playerCtx)) return 0;
    const uint32_t owner = Read32(s_playerCtx + 0x28);
    if (!IsGuestEa(owner)) return 0;
    const uint32_t body = Read32(owner + 0x84);
    return IsGuestEa(body) ? body : 0;
}

uint32_t PlayerStateMachine()
{
    if (!IsGuestEa(s_playerCtx)) return 0;
    const uint32_t owner = Read32(s_playerCtx + 0x28);
    return IsGuestEa(owner) ? Read32(owner + 0x80) : 0;
}

struct Chaser
{
    int state = -1;
    double lastLog = -1e9;
    double lastT = -1e9;
    float lastSonic = 0.0f;
    float lastSelf = 0.0f;
};
std::unordered_map<uint32_t, Chaser> s_chasers;

constexpr double kLogEvery = 1.0 / 60.0;  // game seconds between periodic lines
constexpr int kNoState = -1;

void LogLine(PPCContext& ctx, uint8_t* base, uint32_t self, Chaser& c, const char* why)
{
    const double now = Perf_GuestSimSeconds();
    float sonic = 0.0f, mine = 0.0f;
    const bool hasSonic = VirtualF(ctx, base, Read32(self + 0x1B0), 0x24, sonic);
    const bool hasMine = VirtualF(ctx, base, Read32(self + 0x1B4), 0x24, mine);
    const uint32_t mover = Read32(self + 0x1B8);
    const float speed = IsGuestEa(mover) ? F(mover + 0x2C) : 0.0f;
    float vSonic = 0.0f, vMine = 0.0f;
    if (now > c.lastT && c.lastT > -1e8)
    {
        vSonic = (float)((sonic - c.lastSonic) / (now - c.lastT));
        vMine = (float)((mine - c.lastSelf) / (now - c.lastT));
    }
    c.lastT = now;
    c.lastSonic = sonic;
    c.lastSelf = mine;
    LOG_INFO("bigchaser{}: t={:.4f} dt={:.5f} obj={:08x} state={} mode={} sonic={}{:.1f} self={}{:.1f} "
             "gap={:.1f} trail={:.1f} at24c={:.1f} speed={:.0f} vSonic={:.0f} vSelf={:.0f} n={}",
             why, now, Perf_CurrentGuestDt(), self, c.state, Read32(self + 0x248), hasSonic ? "" : "?",
             sonic, hasMine ? "" : "?", mine, sonic - mine, F(self + 0x258), F(self + 0x24C), speed,
             vSonic, vMine, Read32(self + 0x25C));
}

}  // namespace

bool BigChaserDiag_Enabled() { return Diag(); }

// Called from laser_diag.cpp's PlayerChangeState override (r4 state id): Sonic's state changes
// while a chaser is alive (hurt and death show up here).
bool DashDiag_Tracing();

void BigChaserDiag_OnPlayerState(uint32_t pctx, uint32_t id, uint32_t lr)
{
    if (IsGuestEa(pctx)) s_playerCtx = pctx;
    if (DashDiag_Tracing())
        LOG_INFO("dash-state: t={:.4f} state={:#x} lr={:08x}", Perf_GuestSimSeconds(), id, lr);
    if (!Diag() || s_chasers.empty()) return;
    LOG_INFO("bigchaser-sonic: t={:.4f} state={:#x} lr={:08x}", Perf_GuestSimSeconds(), id, lr);
}

// fn_8004D720: r3 state machine, r4 state id. Every state change; Sonic's are logged.
PPC_OVERRIDE(StateMachineChange)
{
    const uint32_t sm = ctx.r[3];
    const uint32_t id = ctx.r[4];
    const uint32_t lr = (uint32_t)ctx.lr;
    PPC_ORIGINAL(StateMachineChange);
    if (DashDiag_Tracing() && sm != 0 && IsGuestEa(sm))
    {
        const uint32_t body = PlayerBody();
        LOG_INFO("dash-sm: t={:.4f} sm={:08x} player_sm={} state={:#x} lr={:08x} y={:.1f}", Perf_GuestSimSeconds(),
                 sm, sm == PlayerStateMachine(), id, lr, body ? F(body + 0x5C) : 0.f);
    }
    if (!Diag() || s_chasers.empty() || sm == 0 || sm != PlayerStateMachine()) return;
    const uint32_t body = PlayerBody();
    LOG_INFO("bigchaser-sonicsm: t={:.4f} state={:#x} ok={} lr={:08x} pos=({:.1f},{:.1f},{:.1f}) vel=({:.1f},{:.1f},{:.1f})",
             Perf_GuestSimSeconds(), id, ctx.r[3], lr, body ? F(body + 0x58) : 0.f, body ? F(body + 0x5C) : 0.f,
             body ? F(body + 0x60) : 0.f, body ? F(body + 0xC) : 0.f, body ? F(body + 0x10) : 0.f,
             body ? F(body + 0x14) : 0.f);
}

// fn_801E7474: r3 self, r4 -> {dt}
PPC_OVERRIDE(BigChaserUpdate)
{
    const uint32_t self = ctx.r[3];
    const uint32_t col0 = Read32(self + 0x1A8), col1 = Read32(self + 0x1AC);
    // Entries of an earlier chaser at this address (a restart) whose colliders were freed: never
    // call fn_80115330 on them. Its own colliders keep their state.
    for (auto it = s_arms.begin(); it != s_arms.end();)
    {
        if (it->second.self == self && it->first != col0 && it->first != col1)
            it = s_arms.erase(it);
        else
            ++it;
    }
    for (uint32_t col : { col0, col1 })
        if (IsGuestEa(col)) s_arms[col].self = self;
    if (Diag())
    {
        const bool fresh = s_chasers.find(self) == s_chasers.end();
        if (fresh)
            LOG_INFO("bigchaser-new: t={:.4f} obj={:08x} mode={} trail={:.1f}", Perf_GuestSimSeconds(), self,
                     Read32(self + 0x248), F(self + 0x258));
    }
    const double now = Perf_GuestSimSeconds();
    const float dt = Perf_CurrentGuestDt();
    Step30& st = s_step[self];
    const bool shortStep = dt > 0.0f && dt < kRefDt * 0.999f;
    if (st.active && (!Punch30() || !shortStep || now > st.until))
        st.active = false;
    if (!st.active) st.hasPose[0] = st.hasPose[1] = false;
    // The robot animates at the host rate. The punch clock counts its game time from the warning;
    // a host step that crosses one of its marks (kPhase + n/30) is where the 30 FPS run steps.
    // Decided before the update, so the fist bone callbacks know it.
    st.mark = true;
    if (st.active)
    {
        st.elapsed += dt;
        const long k = (long)std::floor((st.elapsed - kPhase) / kRefDt + 1e-4);
        st.mark = k > st.lastK;
        if (st.mark) st.lastK = k;
    }
    PPC_ORIGINAL(BigChaserUpdate);
    // 30 FPS hit test schedule for the arm hit boxes the game has on: during the punch, only on
    // the clock's marks; otherwise on the steps that cross a 1/30 s mark from when it came on.
    for (auto& [col, a] : s_arms)
    {
        if (a.self != self || !a.on) continue;
        bool want = true;
        if (st.active)
            want = st.mark;
        else if (Punch30() && shortStep)
        {
            const long k = (long)((now - a.t0) / kRefDt + 1e-4);
            want = k > a.lastK;
            if (want) a.lastK = k;
        }
        if (want != a.inWorld)
        {
            ApplyArm(ctx, base, col, want);
            a.inWorld = want;
        }
        if (Diag() && now < s_traceUntil)
            LOG_INFO("bigchaser-armtest: t={:.4f} col={:08x} test={}", now, col, want ? 1 : 0);
    }
    if (!Diag()) return;
    if (const uint32_t sm = PlayerStateMachine(); IsGuestEa(sm))
    {
        static uint32_t lastId = 0xFFFFFFFFu;
        const uint32_t id = Read32(sm + 0x30);
        if (id != lastId)
        {
            const uint32_t body = PlayerBody();
            const uint32_t st = Read32(sm + 0x2C);
            LOG_INFO("bigchaser-sonicnow: t={:.4f} state={:#x} (was {:#x}) vt={:08x} pos=({:.1f},{:.1f},{:.1f}) "
                     "vel=({:.1f},{:.1f},{:.1f})",
                     now, id, lastId, IsGuestEa(st) ? Read32(st) : 0, body ? F(body + 0x58) : 0.f,
                     body ? F(body + 0x5C) : 0.f, body ? F(body + 0x60) : 0.f, body ? F(body + 0xC) : 0.f,
                     body ? F(body + 0x10) : 0.f, body ? F(body + 0x14) : 0.f);
            lastId = id;
        }
    }
    Chaser& c = s_chasers[self];
    if (now - c.lastLog >= kLogEvery)
    {
        c.lastLog = now;
        LogLine(ctx, base, self, c, "");
    }
}

// fn_80115330: r3 damage collider, r4 on. Shared by every enemy; chaser arms are tracked.
PPC_OVERRIDE(DamageColliderEnable)
{
    const uint32_t col = ctx.r[3];
    auto it = s_arms.find(col);
    if (it == s_arms.end())
    {
        PPC_ORIGINAL(DamageColliderEnable);
        return;
    }
    Arm& a = it->second;
    const bool on = ctx.r[4] != 0;
    const double now = Perf_GuestSimSeconds();
    if (on && !a.on)
    {
        a.t0 = now;
        a.lastK = -1;  // the update loop tests this step (mark 0), as at 30 FPS
        s_traceUntil = now + 4.0;
    }
    if (!on && a.on)
    {
        auto st = s_step.find(a.self);
        if (st != s_step.end() && st->second.active)
        {
            st->second.active = false;
            if (Diag()) LOG_INFO("bigchaser-step30: t={:.4f} off", now);
        }
    }
    a.on = on;
    a.inWorld = on;
    if (Diag())
        LOG_INFO("bigchaser-armbox: t={:.4f} col={:08x} on={} lr={:08x}", now, col, on ? 1 : 0, (uint32_t)ctx.lr);
    PPC_ORIGINAL(DamageColliderEnable);
}

// fn_801E87B8 / fn_801E88A8: r3 self, r5 bone matrix; place the arm hit boxes on the fists.
void LogFist(PPCContext& ctx, uint8_t* base, int arm)
{
    const double now = Perf_GuestSimSeconds();
    if (!Diag() || now >= s_traceUntil) return;
    const uint32_t m = ctx.r[5];
    if (!IsGuestEa(m)) return;
    const float fx = F(m + 0xC), fy = F(m + 0x1C), fz = F(m + 0x2C);
    float p[3] = {};
    const uint32_t body = PlayerBody();
    const bool hp = body != 0;
    if (hp)
        for (int i = 0; i < 3; ++i) p[i] = F(body + 0x58 + 4 * i);
    const float dx = fx - p[0], dy = fy - p[1], dz = fz - p[2];
    LOG_INFO("bigchaser-fist{}: t={:.4f} dt={:.5f} fist=({:.1f},{:.1f},{:.1f}) sonic={}({:.1f},{:.1f},{:.1f}) dist={:.1f}",
             arm, now, Perf_CurrentGuestDt(), fx, fy, fz, hp ? "" : "?", p[0], p[1], p[2],
             std::sqrt(dx * dx + dy * dy + dz * dz));
}

// During the punch clock the hit box is placed at the fist's pose from the last mark, not the
// current one. At 30 FPS a step's hit test sees the pose placed the step before, so the pose the
// fist reaches in the step its hit box goes off is never tested (logged at 30 FPS: closest tested
// pose 43.6 from Sonic, the untested next one 21.7). The bone matrix is restored afterwards.
template <typename F>
void PlaceArm(PPCContext& ctx, uint8_t* base, int arm, F&& original)
{
    LogFist(ctx, base, arm);
    const uint32_t self = ctx.r[3];
    const uint32_t m = ctx.r[5];
    auto it = s_step.find(self);
    if (it == s_step.end() || !it->second.active || !IsGuestEa(m))
    {
        original();
        return;
    }
    Step30& st = it->second;
    uint32_t now[12];
    for (int i = 0; i < 12; ++i) now[i] = Read32(m + 4 * i);
    if (st.hasPose[arm])
    {
        for (int i = 0; i < 12; ++i) Write32(m + 4 * i, st.pose[arm][i]);
        original();
        for (int i = 0; i < 12; ++i) Write32(m + 4 * i, now[i]);
    }
    else
        original();
    if (st.mark)
    {
        std::memcpy(st.pose[arm], now, sizeof(now));
        st.hasPose[arm] = true;
    }
}

PPC_OVERRIDE(BigChaserArm0Bone)
{
    PlaceArm(ctx, base, 0, [&] { PPC_ORIGINAL(BigChaserArm0Bone); });
}

PPC_OVERRIDE(BigChaserArm1Bone)
{
    PlaceArm(ctx, base, 1, [&] { PPC_ORIGINAL(BigChaserArm1Bone); });
}

// fn_800E1948: r3 enemy, r4 new state id. Shared by every enemy; only chasers are logged.
PPC_OVERRIDE(EnemyChangeState)
{
    const uint32_t self = ctx.r[3];
    const uint32_t id = ctx.r[4];
    PPC_ORIGINAL(EnemyChangeState);
    if (!Diag()) return;
    auto it = s_chasers.find(self);
    if (it == s_chasers.end()) return;
    it->second.state = (int)id;
    char why[32];
    std::snprintf(why, sizeof(why), "-state%u", id);
    LogLine(ctx, base, self, it->second, why);
}

// fn_801E81D4: r3 self. Explosion at the chaser (fly chase caught up with Sonic, or a wall).
PPC_OVERRIDE(BigChaserCatch)
{
    const uint32_t self = ctx.r[3];
    if (Diag())
    {
        Chaser& c = s_chasers[self];
        LogLine(ctx, base, self, c, "-explode");
        LOG_INFO("bigchaser-explode: lr={:08x}", (uint32_t)ctx.lr);
    }
    PPC_ORIGINAL(BigChaserCatch);
    s_hist.erase(self);
    // The chaser is gone: its arm colliders may be freed and their addresses reused.
    std::erase_if(s_arms, [&](const auto& kv) { return kv.second.self == self; });
    s_step.erase(self);
    if (Diag()) s_chasers.erase(self);
}

// fn_801E84D4: r3 self, r6 -> event id (animation key events of the arm attacks)
PPC_OVERRIDE(BigChaserArmEvent)
{
    const uint32_t self = ctx.r[3];
    const uint32_t ev = IsGuestEa(ctx.r[6]) ? Read32(ctx.r[6]) : 0xFFFFFFFFu;
    if (Diag())
    {
        Chaser& c = s_chasers[self];
        char why[32];
        std::snprintf(why, sizeof(why), "-arm%u", ev);
        LogLine(ctx, base, self, c, why);
    }
    PPC_ORIGINAL(BigChaserArmEvent);
    // Events 0/1: punch warning (~0.8 s before the hit box). Start the punch's 30 FPS clock.
    const float dt = Perf_CurrentGuestDt();
    if ((ev == 0 || ev == 1) && Punch30() && dt > 0.0f && dt < kRefDt * 0.999f)
    {
        Step30& st = s_step[self];
        if (!st.active)
        {
            st.active = true;
            st.elapsed = 0.0;
            st.lastK = -1;
            st.hasPose[0] = st.hasPose[1] = false;
            st.until = Perf_GuestSimSeconds() + 2.5;
            if (Diag())
                LOG_INFO("bigchaser-step30: t={:.4f} on (event {})", Perf_GuestSimSeconds(), ev);
        }
    }
}

// fn_801E77E8: r3 self, f1 dt. The chase move (every state while the robot follows Sonic).
PPC_OVERRIDE(BigChaserChaseMove)
{
    const uint32_t self = ctx.r[3];
    const float dt = (float)ctx.f[1].f64;
    if (!IsGuestEa(self))
    {
        PPC_ORIGINAL(BigChaserChaseMove);
        return;
    }
    Hist& h = s_hist[self];
    const double now = Perf_GuestSimSeconds();
    if (now - h.t > 0.1) h.n = 0;  // a new chaser at a reused address, or a reloaded stage
    h.t = now;
    const bool fix = Enabled() && h.n >= 2 && Read32(self + 0x248) != 2 && dt > 0.0f &&
                     dt < kRefDt * 0.999f && h.dt > 0.0f;
    float add = 0.0f;
    const float trail = F(self + 0x258);
    if (fix)
    {
        float v = (h.last - h.prev) / h.dt;
        if (!(v > 0.0f)) v = 0.0f;
        if (v > kMaxSpeed) v = kMaxSpeed;  // respawn or path switch: no sensible speed
        add = v * (kRefDt - dt);
        WriteF32(self + 0x258, trail + add);
    }
    float before = 0.0f;
    if (Diag()) VirtualF(ctx, base, Read32(self + 0x1B4), 0x24, before);
    PPC_ORIGINAL(BigChaserChaseMove);
    if (fix && F(self + 0x258) == trail + add)
        WriteF32(self + 0x258, trail);
    const float read = F(self + 0x24C);
    h.prev = h.last;
    h.last = read;
    h.dt = dt;
    if (h.n < 2) ++h.n;
    if (!Diag()) return;
    float after = 0.0f;
    VirtualF(ctx, base, Read32(self + 0x1B4), 0x24, after);
    Chaser& c = s_chasers[self];
    const float target = read - trail - add;
    if (target - after < 60.0f)
        LOG_INFO("bigchaser-move: t={:.4f} dt={:.5f} obj={:08x} sonic={:.1f} target={:.1f} self={:.1f}->{:.1f} "
                 "left={:.2f} add={:.2f} state={}",
                 Perf_GuestSimSeconds(), dt, self, read, target, before, after, target - after, add, c.state);
}

// fn_8053E7E4: r3 sender messenger (+4 sender id), r4 target id, r5 message (+4 id). Every message
// in the game; logged during the punch trace, each (caller, id, target) once per 0.05 s.
void DashDiag_OnSend(uint32_t msg, uint32_t to, uint32_t lr, uint32_t body);

uint32_t BigChaser_PlayerBody() { return PlayerBody(); }

PPC_OVERRIDE(SendMessage)
{
    const double now = Perf_GuestSimSeconds();
    if (IsGuestEa(ctx.r[5])) DashDiag_OnSend(ctx.r[5], ctx.r[4], (uint32_t)ctx.lr, PlayerBody());
    if (Diag() && now < s_traceUntil && IsGuestEa(ctx.r[5]))
    {
        static std::unordered_map<uint64_t, double> seen;
        const uint32_t msg = ctx.r[5];
        const uint32_t id = Read32(msg + 4);
        const uint32_t lr = (uint32_t)ctx.lr;
        const uint64_t key = ((uint64_t)lr << 32) ^ ((uint64_t)id << 16) ^ ctx.r[4];
        auto it = seen.find(key);
        if (it == seen.end() || now - it->second > 0.05)
        {
            seen[key] = now;
            const uint32_t from = IsGuestEa(ctx.r[3]) ? Read32(ctx.r[3] + 4) : 0;
            LOG_INFO("bigchaser-msg: t={:.4f} id={:#x} vt={:08x} from={:#x} to={:#x} lr={:08x}", now, id,
                     Read32(msg), from, ctx.r[4], lr);
        }
    }
    PPC_ORIGINAL(SendMessage);
}
