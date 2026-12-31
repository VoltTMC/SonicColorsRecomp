// Netplay puppets — other players drawn as Sonic, with their own animation.
//
// Sonic's models are drawn by nw4r DrawResMdlDirectly (fn_805B07D0), which takes the view-space
// palettes as arguments: r4 ViewPos[] (3×4), r5 ViewNrm[] (3×3), r6 ViewEnv[] (3×4). The
// display lists load bone matrices from those arrays (indexed XF), so calling the original
// again with other arrays draws another Sonic through the game's own path: same materials,
// lights and shaders, nothing new in the renderer.
//
// Pose: the sender reads the body model's bone World matrices (ResMdl node dictionary →
// mtxID), relative to the player transform W (body +0x58 position, +0x74 rotation), and sends
// them with the layout keys of the player models it drew (body, spin ball, …).
// The receiver, at a local player-model draw pass, builds for each puppet and each model it
// drew a World palette:
//   body with bones:  local World palette, bone entries replaced by W_remote · bone
//   other models:     local World palette shifted so its root sits at the remote position
// and runs the game's own CalcView CPU fallback (fn_805AE000) into its own buffers with the
// current camera V. That computes ViewPos/ViewNrm/ViewEnv including envelope (skin blend)
// matrices. Then it draws with the arguments cached from that model's local draws.
// V comes from the palettes being drawn (ViewPos[0] · World[0]⁻¹), so it is exact.
//
// Buffers live in high MEM2 that the game never uses (above its arena 0x935E0000 and
// IOS's 0x93600000–0x93620000 range; IOS is emulated on the host). Three frames rotate, so
// the GX thread can read one while the guest fills the next.
#include "netplay_internal.h"
#include "netplay_math.h"
#include "../cpu/ppc_context.h"
#include "../debug/pose_capture.h"
#include "../game_addrs.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../gx/shadergen.h"   // kBpHostTint

extern "C" void mmio_write8(uint32_t ea, uint32_t v);

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <format>
#include <map>
#include <mutex>
#include <vector>

namespace {

// Per-frame scratch (palettes, replacement copies) for puppet draws, in high MEM2 above
// the game arena (0x935E0000) and the IOS buffers (0x93600000–0x93620000), which nothing
// else uses. 3 MiB = 3 frames × 1 MiB. A Sonic puppet takes about 45 KiB a frame, so this
// covers kMaxPuppets with room to spare.
constexpr uint32_t kArena = 0x93D00000;
constexpr uint32_t kRegion = 0x100000;
constexpr int kMaxPuppets = 8;
// A move in one update this far (world units; two Sonics side by side are ~10 apart), and
// 10× the player's average, is a respawn or teleport: the puppet snaps there.
constexpr float kSnapMinDist = 600.0f;   // = the targets netplay.cpp passes (8)
constexpr int kRing = 3;
constexpr uint32_t kGhostId = 0xFFFFFFFFu;
constexpr int64_t kGhostDelayMs = 1000;

int64_t NowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool EnvFlag(const char* name, bool fallback)
{
    const char* v = std::getenv(name);
    if (!v || !v[0]) return fallback;
    return v[0] != '0';
}

const bool s_enabled = EnvFlag("SCR_NET_PUPPETS", true);
const bool s_ghost = EnvFlag("SCR_NET_GHOST", false);
// Material snapshots (see ReplSnap): off by default. The white / cyan ghost body turned out to
// be the ignore-material draw mode, not changed materials.
const bool s_matSnap = EnvFlag("SCR_NET_MATSNAP", false);
// Puppets are tinted with their player's marker colour (SCR_NET_TINT=0: off).
const bool s_tint = EnvFlag("SCR_NET_TINT", true);

// --- 3×4 affine helpers (row-major, GC MTX) ----------------------------------
using M34 = PoseMtx3x4;

M34 Mul(const M34& a, const M34& b)
{
    M34 r{};
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 4; j++)
        {
            float s = a.m[i * 4 + 0] * b.m[0 * 4 + j] + a.m[i * 4 + 1] * b.m[1 * 4 + j] + a.m[i * 4 + 2] * b.m[2 * 4 + j];
            if (j == 3) s += a.m[i * 4 + 3];
            r.m[i * 4 + j] = s;
        }
    return r;
}

M34 FromPose(const NetPose& p)
{
    M34 r{};
    for (int i = 0; i < 3; i++)
    {
        r.m[i * 4 + 0] = p.rot[i * 3 + 0];
        r.m[i * 4 + 1] = p.rot[i * 3 + 1];
        r.m[i * 4 + 2] = p.rot[i * 3 + 2];
        r.m[i * 4 + 3] = p.pos[i];
    }
    return r;
}

void Orthonormalize(float* rot)
{
    float* x = rot + 0;
    float* y = rot + 3;
    float* z = rot + 6;
    auto norm = [](float* v) {
        const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l > 1e-6f) { v[0] /= l; v[1] /= l; v[2] /= l; }
    };
    auto dot = [](const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    norm(x);
    const float dy = dot(x, y);
    for (int i = 0; i < 3; i++) y[i] -= dy * x[i];
    norm(y);
    z[0] = x[1] * y[2] - x[2] * y[1];
    z[1] = x[2] * y[0] - x[0] * y[2];
    z[2] = x[0] * y[1] - x[1] * y[0];
}

bool GuestOk(uint32_t ea)
{
    const uint32_t hi = ea >> 28, phys = ea & 0x3FFFFFFFu;
    if (hi == 0x8) return phys + 0x40u <= MEM1_SIZE;
    if (hi == 0x9) return phys >= 0x10000000u && phys + 0x40u <= 0x10000000u + MEM2_SIZE;
    return false;
}

float RdF(uint32_t a) { return std::bit_cast<float>(Read32(a)); }
void WrF(uint32_t a, float f) { Write32(a, std::bit_cast<uint32_t>(f)); }

bool ReadM34(uint32_t ea, M34& out)
{
    if (!GuestOk(ea)) return false;
    for (int i = 0; i < 12; i++)
    {
        out.m[i] = RdF(ea + 4 * i);
        if (!std::isfinite(out.m[i])) return false;
    }
    return true;
}

void WriteM34(uint32_t ea, const M34& m)
{
    for (int i = 0; i < 12; i++) WrF(ea + 4 * i, m.m[i]);
}

uint32_t Align32(uint32_t n) { return (n + 31u) & ~31u; }

bool RigidRot(const M34& m)
{
    const float* a = m.m;
    auto dot = [&](int r, int q) { return a[r * 4] * a[q * 4] + a[r * 4 + 1] * a[q * 4 + 1] + a[r * 4 + 2] * a[q * 4 + 2]; };
    for (int r = 0; r < 3; r++)
        if (std::fabs(dot(r, r) - 1.0f) > 0.05f) return false;
    return std::fabs(dot(0, 1)) < 0.05f && std::fabs(dot(0, 2)) < 0.05f && std::fabs(dot(1, 2)) < 0.05f;
}

// --- ResMdl node dictionary → bone mtxIDs (cached per ResMdl) -----------------
// ResMdl +0x14: offset to the node ResDic; entry i data = dic + s32 at dic+8+(i+1)*0x10+0xC;
// ResNode +0x10: mtxID (see runtime/debug/pose_capture.h).
std::map<uint32_t, std::vector<uint16_t>> s_boneIds;

// Guest addresses of a ResMdl's ResNodes, node-dict order (same as BoneIds).
std::map<uint32_t, std::vector<uint32_t>> s_nodeAddrs;

const std::vector<uint32_t>& NodeAddrs(uint32_t resMdl)
{
    auto it = s_nodeAddrs.find(resMdl);
    if (it != s_nodeAddrs.end()) return it->second;
    std::vector<uint32_t>& out = s_nodeAddrs[resMdl];
    if (!GuestOk(resMdl + 0x14)) return out;
    const int32_t toDic = (int32_t)Read32(resMdl + 0x14);
    if (toDic <= 0 || toDic > 0x100000) return out;
    const uint32_t dic = resMdl + (uint32_t)toDic;
    if (!GuestOk(dic + 8)) return out;
    const uint32_t num = Read32(dic + 4);
    if (num == 0 || num > 256) return out;
    for (uint32_t i = 0; i < num; i++)
    {
        const int32_t ofs = (int32_t)Read32(dic + 8 + (i + 1) * 0x10 + 0xC);
        const uint32_t node = dic + (uint32_t)ofs;
        if (ofs == 0 || !GuestOk(node + 0x18)) { out.clear(); return out; }
        out.push_back(node);
    }
    return out;
}

constexpr uint32_t kNodeVisible = 0x100;   // nw4r ResNodeData flags (+0x14)
// A node's id (ResNode +0xC): its byte in a replacement's vis array. Puppet copies of that
// array are 256 bytes; ids past that are left alone (none in Sonic's models: 78 nodes).
constexpr uint32_t kVisArrayBytes = 256;
uint32_t NodeId(uint32_t node) { return Read32(node + 0xC); }

// nw4r DrawResMdlReplacement (DrawResMdlDirectly r9): +4 u8* visArray, one byte per node
// (indexed by node id, ResNode +0xC); when null, the ResNode flag 0x100 decides
// (fn_805B0660). +0 is 1 for Sonic's body; then material/shape override arrays. The game
// hides the body during the spin ball by clearing visArray bytes.
constexpr uint32_t kReplSize = 0x40;   // copied whole; only the vis pointer is replaced

uint32_t ReplVis(uint32_t repl)
{
    if (!repl || !GuestOk(repl)) return 0;
    const uint32_t vis = Read32(repl + 4);
    return GuestOk(vis) ? vis : 0;
}

// Node visibility bits (node-dict order): the ResNode flag and, when the draw has a
// replacement with a vis array, its byte too.
void ReadVis(uint32_t resMdl, uint32_t repl, uint8_t* bits)
{
    std::memset(bits, 0, kNetMaxBones / 8);
    const std::vector<uint32_t>& nodes = NodeAddrs(resMdl);
    const uint32_t vis = ReplVis(repl);
    for (size_t i = 0; i < nodes.size() && i < (size_t)kNetMaxBones; i++)
    {
        bool on = (Read32(nodes[i] + 0x14) & kNodeVisible) != 0;
        if (on && vis && NodeId(nodes[i]) < kVisArrayBytes) on = Read8(vis + NodeId(nodes[i])) != 0;
        if (on) bits[i / 8] |= (uint8_t)(1u << (i % 8));
    }
}

const std::vector<uint16_t>& BoneIds(uint32_t resMdl)
{
    auto it = s_boneIds.find(resMdl);
    if (it != s_boneIds.end()) return it->second;
    std::vector<uint16_t>& ids = s_boneIds[resMdl];
    if (!GuestOk(resMdl + 0x14)) return ids;
    const int32_t toDic = (int32_t)Read32(resMdl + 0x14);
    if (toDic <= 0 || toDic > 0x100000) return ids;
    const uint32_t dic = resMdl + (uint32_t)toDic;
    if (!GuestOk(dic + 8)) return ids;
    const uint32_t num = Read32(dic + 4);
    if (num == 0 || num > 256) return ids;
    for (uint32_t i = 0; i < num; i++)
    {
        const int32_t ofs = (int32_t)Read32(dic + 8 + (i + 1) * 0x10 + 0xC);
        if (ofs == 0) { ids.clear(); return ids; }
        const uint32_t node = dic + (uint32_t)ofs;
        if (!GuestOk(node + 0x10)) { ids.clear(); return ids; }
        ids.push_back((uint16_t)Read32(node + 0x10));
    }
    return ids;
}

// --- ResMdl name (nw4r revision 11: s32 offset at +0x48 to a length-prefixed string) ---
std::map<uint32_t, std::string> s_names;

bool ReadName(uint32_t str, std::string& out)
{
    if (!GuestOk(str - 4) || !GuestOk(str)) return false;
    std::string s;
    for (int i = 0; i < 64; i++)
    {
        const uint8_t c = Read8(str + i);
        if (!c) break;
        if (c < 0x20 || c > 0x7E) return false;
        s.push_back((char)c);
    }
    if (s.empty() || s.size() >= 64 || Read32(str - 4) != s.size()) return false;
    out = std::move(s);
    return true;
}

// Uncached: what the ResMdl at this address is called now ("" if unreadable).
std::string ReadModelName(uint32_t resMdl)
{
    std::string name;
    if (!GuestOk(resMdl + 0x60)) return name;
    // +0x48 first; then scan the header's other offsets, in case of another revision.
    for (uint32_t off : { 0x48u, 0x44u, 0x4Cu, 0x40u, 0x50u, 0x3Cu, 0x54u, 0x38u, 0x58u })
    {
        // The BRRES string pool sits at the end of the file, past any textures: the
        // offset can be large (and, for some layouts, negative).
        const int32_t rel = (int32_t)Read32(resMdl + off);
        if (rel == 0 || rel > 0x4000000 || rel < -0x4000000) continue;
        if (ReadName(resMdl + (uint32_t)rel, name)) break;
    }
    return name;
}

const std::string& ModelName(uint32_t resMdl)
{
    auto it = s_names.find(resMdl);
    if (it != s_names.end()) return it->second;
    return s_names[resMdl] = ReadModelName(resMdl);
}

uint32_t Fnv1a(const std::string& s)
{
    uint32_t h = 2166136261u;
    for (unsigned char c : s) h = (h ^ c) * 16777619u;
    return h;
}

// --- guest-thread state -------------------------------------------------------
struct Puppet
{
    uint32_t id = 0;
    uint32_t color = 0;    // ABGR
    NetPose pose;          // smoothed
    NetBonePose bones;     // shown this frame: interpolated
    NetBonePose prev, latest;   // the two newest bone updates
    int64_t arrivalMs = 0;      // when `latest` arrived
    float intervalMs = 16.7f;   // measured gap between updates
    float lastTarget[3]{};      // the previous update's position, and the typical move per
    float stepAvg = 0;          // update: a far bigger jump is a respawn or teleport
    bool fresh = true;
};

// Bones are shown going from the previous update to the latest over the measured update
// gap (one update of delay, so the animation is continuous at any frame rate).
void InterpolateBones(Puppet& p, const NetBonePose& in, int64_t now)
{
    if (p.fresh || in.seq != p.latest.seq)
    {
        p.prev = p.fresh ? in : p.latest;
        const int64_t gap = now - p.arrivalMs;
        if (!p.fresh && gap > 4 && gap < 250) p.intervalMs = p.intervalMs * 0.8f + (float)gap * 0.2f;
        p.arrivalMs = now;
    }
    p.latest = in;   // also picks up the second half of a split update
    p.bones = in;
    const NetBonePose& a = p.prev;
    if (a.count != in.count || a.modelKey != in.modelKey || !in.count) return;
    const float t = std::clamp((float)(now - p.arrivalMs) / std::max(p.intervalMs, 1.0f), 0.0f, 1.0f);
    if (t >= 1.0f) return;
    // Rotation by slerp, scale and translation linearly: element-wise blending shrank bones
    // that turn a lot between updates (the spinning ball).
    for (int j = 0; j < in.count; j++) netmath::BlendM34(a.local[j], in.local[j], t, p.bones.local[j]);
    for (int i = 0; i < in.drawnCount && i < kNetMaxDrawn; i++)
        for (int d = 0; d < a.drawnCount && d < kNetMaxDrawn; d++)
            if (a.drawnKeys[d] == in.drawnKeys[i]) netmath::BlendM34(a.drawnRel[d], in.drawnRel[i], t, p.bones.drawnRel[i]);
}

std::map<uint32_t, Puppet> s_puppets;
struct GhostSample
{
    int64_t ms;
    NetPose pose;
    NetBonePose bones;
};
std::deque<GhostSample> s_ghostHistory;
uint32_t s_sonicScn = 0;   // body model (the camera derivation's pick)
uint32_t s_bodyEa = 0;
uint32_t s_frame = 0;
int64_t s_lastMs = 0;

// Models seen in CalcWorld this frame (any size), to find the ones attached to the player:
// the body, and whatever replaces or joins it (spin ball while jumping, separate parts).
struct PlayerMdl
{
    uint32_t scn = 0;
    uint16_t n = 0;                  // ViewPos / draw matrices (+0x102)
    uint16_t nWorld = 0;             // World palette entries: also covers every node's mtxID
                                     // (Sonic: 193 drawn, nodes up to 212)
    uint32_t key = 0;
    uint32_t view0 = 0, view1 = 0;   // ViewPos slot 0 / slot 1
};

struct Cand
{
    uint32_t scn = 0;
    uint16_t n = 0;
    float t[3]{};   // World[0] translation
};
std::vector<Cand> s_cands;
std::vector<uint32_t> s_calcedLast;                  // models CalcWorld'd last frame
std::map<uint32_t, PlayerMdl> s_sceneSlots;          // ViewPos slot → other (scene) models, for
                                                     // the camera and as draw anchors
std::vector<std::pair<uint32_t, bool>> s_drawLog;
// Player models drawn in frames where the body was shown (eyelids, mouth): safe anchors for
// puppet models this game is not drawing. The ball / spin effect are not: their draws leave
// additive, glowing state behind that a following draw inherits.
std::vector<uint32_t> s_companionKeys;
bool s_companionShownPrev = false;   // a companion (or the body) was shown last frame    // local player draws this frame: scn, calced

// A model's palettes are current only if its CalcWorld ran (this frame so far, or last frame).
bool Calced(uint32_t scn)
{
    for (const Cand& c : s_cands)
        if (c.scn == scn) return true;
    return std::find(s_calcedLast.begin(), s_calcedLast.end(), scn) != s_calcedLast.end();
}

std::vector<PlayerMdl> s_playerMdls;          // for this frame's draws (picked last frame end)
std::map<uint32_t, uint16_t> s_loggedMdls;

// Draw arguments seen for each local player model and pass (r7 opa / r8 xlu pattern).
struct CachedCall
{
    uint32_t scn = 0;
    uint32_t resMdl = 0;   // *r3
    uint32_t r7 = 0, r8 = 0, r9 = 0, r10 = 0;
};
std::map<uint64_t, CachedCall> s_calls;       // key << 8 | pass
std::map<uint32_t, PlayerMdl> s_mdlByKey;     // last local model seen for each key

// Per frame.
uint32_t s_allocOff = 0;
struct Built
{
    int k;
    uint32_t key;
    uint32_t resWord, pos, nrm, env;
    bool ok;
};
std::vector<Built> s_built;
std::vector<uint64_t> s_curDrawnKP, s_prevDrawnKP;   // local (key << 8 | pass) drawn this / last frame
std::vector<uint64_t> s_doneKP;                      // puppet draws done this frame (| slot << 40)
uint16_t s_anchorN[4]{};                             // biggest local model per pass, last frame
uint32_t s_drawnKeysNow[kNetMaxDrawn]{};
float s_drawnRelNow[kNetMaxDrawn][12]{};
uint8_t s_drawnVisNow[kNetMaxDrawn][kNetMaxBones / 8]{};
uint8_t s_drawnCountNow = 0;
M34 s_hookView{};
bool s_hookViewOk = false;
uint16_t s_hookViewN = 0;   // matrices of the model the view came from (largest wins; 1-matrix ones never)

NetBonePose s_localBones;                     // from the frame just closed
bool s_localBonesOk = false;

// Stats for the debug line (read on the render thread).
uint32_t s_drawsThisFrame = 0;
std::atomic<uint32_t> s_drawsLastFrame{ 0 }, s_puppetCount{ 0 }, s_playerMdlCount{ 0 }, s_boneCount{ 0 },
    s_remoteBones{ 0 };
std::atomic<uint64_t> s_sonicDrawCalls{ 0 }, s_hookCalls{ 0 }, s_calcViewCalls{ 0 };
std::mutex s_failMu;
struct BodyDiag { int anchors = 0, wanted = 0, noCall = 0, noBuild = 0, drawn = 0, drawnAtScene = 0; } s_bodyDiag;

std::string s_lastFail;
void Fail(const char* why)
{
    std::lock_guard lk(s_failMu);
    s_lastFail = why;
}

std::atomic<uint32_t> s_viewFromEntry0{ 0 }, s_viewDisagree{ 0 }, s_sceneViews{ 0 };
std::atomic<float> s_sceneViewErr{ 0 };
std::atomic<uint32_t> s_snapDraws{ 0 };
std::atomic<float> s_viewEntry0Err{ 0 };
std::atomic<uint32_t> s_boneBuilds{ 0 }, s_rigidBodyBuilds{ 0 }, s_rigidWhy{ 0 }, s_envNodeMix{ 0 };
std::atomic<float> s_envMoved{ 0 };

float MaxDiff(const M34& a, const M34& b)
{
    float d = 0;
    for (int i = 0; i < 12; i++) d = std::max(d, std::fabs(a.m[i] - b.m[i]) / (i % 4 == 3 ? 100.0f : 1.0f));
    return d;
}

bool PoseFinite(const NetPose& p)
{
    for (float v : p.pos)
        if (!std::isfinite(v)) return false;
    for (float v : p.rot)
        if (!std::isfinite(v)) return false;
    return true;
}

void ReadBodyPose(uint32_t body, NetPose& p)
{
    for (int i = 0; i < 3; i++) p.pos[i] = RdF(body + 0x58 + 4 * i);
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) p.rot[r * 3 + c] = RdF(body + 0x74 + 4 * (r * 4 + c));
}


// Camera V = ViewPos[i] · World[i]⁻¹. Taken from bone (node) entries, which CalcView
// computes as plain V · World. Palette entry 0 is not necessarily one: it gave a V that
// turned with the animation. Two bones must agree.
bool ViewFrom(const PlayerMdl& m, uint32_t pos, M34& view, bool allowEntry0 = true)
{
    const uint32_t world = Read32(m.scn + 0xEC);
    const std::vector<uint16_t>& ids = BoneIds(Read32(m.scn + 0xE8));
    auto at = [&](uint32_t i, M34& v) {
        M34 w{}, vp{};
        return i < m.n && ReadM34(world + i * 0x30u, w) && ReadM34(pos + i * 0x30u, vp) && Pose_DeriveVHat(vp, w, v);
    };
    M34 e0{};
    const bool e0ok = at(0, e0);
    std::vector<uint16_t> ok;
    for (uint16_t id : ids)
        if (id < m.n) ok.push_back(id);
    if (ok.size() >= 2)
    {
        M34 a{}, b{};
        const uint32_t ia = ok[0], ib = ok[ok.size() / 2];
        if (at(ia, a) && at(ib, b))
        {
            if (MaxDiff(a, b) < 0.01f)
            {
                view = a;
                if (e0ok) s_viewEntry0Err.store(MaxDiff(a, e0), std::memory_order_relaxed);
                return true;
            }
            s_viewDisagree.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
    }
    if (!e0ok || !allowEntry0) return false;
    s_viewFromEntry0.fetch_add(1, std::memory_order_relaxed);
    view = e0;
    return true;
}

uint32_t Alloc(uint32_t bytes)
{
    bytes = Align32(bytes);
    if (s_allocOff + bytes > kRegion) return 0;
    const uint32_t ea = kArena + (s_frame % kRing) * kRegion + s_allocOff;
    s_allocOff += bytes;
    return ea;
}

// Placement reference of a model: its root bone's palette entry (entry 0 can be a hidden,
// zero-scaled bone).
uint32_t RootEntry(uint32_t scn, uint16_t n)
{
    const std::vector<uint16_t>& ids = BoneIds(Read32(scn + 0xE8));
    return (!ids.empty() && ids[0] < n) ? ids[0] : 0;
}

PlayerMdl MakeMdl(uint32_t scn, uint16_t n)
{
    PlayerMdl m;
    m.scn = scn;
    m.n = n;
    m.nWorld = n;
    for (uint16_t id : BoneIds(Read32(scn + 0xE8)))
        if (id < 1024) m.nWorld = std::max<uint16_t>(m.nWorld, (uint16_t)(id + 1));
    m.view0 = Read32(scn + 0xF4);
    m.view1 = m.view0 + Align32(n * 0x30u);
    return m;   // key: AssignKeys
}

// Material snapshot of a local player model, from its last shown draw. The replacement (r9)
// points at the instance's own material copies (chan / TEV colours …), which the game changes
// while the model is hidden (your body glows white during the spin). Puppets are drawn from
// this snapshot. The region spans what the replacement's arrays point into; on use it is
// copied into the puppet arena and every pointer into the region is relocated to the copy.
struct ReplSnap
{
    uint32_t repl = 0, lo = 0;
    uint8_t replBytes[kReplSize]{};
    std::vector<uint8_t> region;
    uint32_t usedFrame = ~0u, copyBase = 0;   // per-frame relocated copy
};
std::map<uint32_t, ReplSnap> s_replSnaps;   // by model key

void SnapRepl(uint32_t key, uint32_t repl)
{
    if (!repl || !GuestOk(repl + kReplSize)) return;
    uint32_t lo = ~0u, hi = 0;
    for (uint32_t o = 0; o < kReplSize; o += 4)
    {
        const uint32_t ptr = Read32(repl + o);
        if (!GuestOk(ptr) || (ptr >= repl && ptr < repl + kReplSize)) continue;
        lo = std::min(lo, ptr & ~3u);
        hi = std::max(hi, ptr + 0x800);
    }
    if (lo == ~0u) return;
    // Grow once to take in the blocks the arrays point at (nearby only).
    for (uint32_t a = lo; a + 4 <= hi && a < lo + 0x10000; a += 4)
    {
        const uint32_t w = Read32(a);
        if (!GuestOk(w) || w + 0x4000 < lo || w > hi + 0x4000) continue;
        lo = std::min(lo, w & ~3u);
        hi = std::max(hi, w + 0x100);
    }
    if (hi - lo > 0x10000 || !GuestOk(lo) || !GuestOk(hi)) return;
    ReplSnap& s = s_replSnaps[key];
    s.repl = repl;
    s.lo = lo;
    std::memcpy(s.replBytes, g_base + repl, kReplSize);
    s.region.assign(g_base + lo, g_base + hi);
}

uint32_t Relocate(const ReplSnap& s, uint32_t w)
{
    return (w >= s.lo && w < s.lo + s.region.size()) ? s.copyBase + (w - s.lo) : w;
}

// The puppet's replacement: the snapshot (relocated), with the puppet's node visibility.
uint32_t PuppetRepl(uint32_t key, uint32_t liveRepl, const uint8_t* vis, const std::vector<uint32_t>& nodes)
{
    auto it = s_replSnaps.find(key);
    if (it == s_replSnaps.end() || it->second.repl != liveRepl) return 0;
    ReplSnap& s = it->second;
    if (s.usedFrame != s_frame)
    {
        const uint32_t size = (uint32_t)s.region.size();
        s.copyBase = Alloc(size);
        if (!s.copyBase) return 0;
        s.usedFrame = s_frame;
        std::memcpy(g_base + s.copyBase, s.region.data(), size);
        for (uint32_t o = 0; o + 4 <= size; o += 4) Write32(s.copyBase + o, Relocate(s, Read32(s.copyBase + o)));
    }
    if (!s.copyBase) return 0;
    const uint32_t copy = Alloc(kReplSize);
    if (!copy) return 0;
    std::memcpy(g_base + copy, s.replBytes, kReplSize);
    for (uint32_t o = 0; o < kReplSize; o += 4) Write32(copy + o, Relocate(s, Read32(copy + o)));
    const uint32_t visArr = Read32(copy + 4);
    if (vis && GuestOk(visArr))
    {
        const uint32_t arr = Alloc(kVisArrayBytes);
        if (arr)
        {
            std::memcpy(g_base + arr, g_base + visArr, kVisArrayBytes);
            for (size_t j = 0; j < nodes.size() && j < (size_t)kNetMaxBones; j++)
                if (const uint32_t id = NodeId(nodes[j]); id < kVisArrayBytes)
                    g_base[arr + id] = (vis[j / 8] >> (j % 8)) & 1;
            Write32(copy + 4, arr);
        }
    }
    return copy;
}

// A BP register write through the GX gather pipe, in order with the game's commands.
void WriteBp(uint32_t reg, uint32_t value)
{
    mmio_write8(0xCC008000u, 0x61);
    mmio_write8(0xCC008000u, reg & 0xFF);
    mmio_write8(0xCC008000u, (value >> 16) & 0xFF);
    mmio_write8(0xCC008000u, (value >> 8) & 0xFF);
    mmio_write8(0xCC008000u, value & 0xFF);
}

// Puppet tint (renderer BP kBpHostTint, 0xRRGGBB): the player's marker colour.
uint32_t PuppetTint(uint32_t c)
{
    if (!s_tint || !c) return 0;
    const uint32_t rgb = ((c & 0xFF) << 16) | (c & 0xFF00) | ((c >> 16) & 0xFF);
    return rgb ? rgb : 1;
}

// Calls the game's CalcView CPU fallback (fn_805AE000).
// CalcView calls a per-matrix function from a table of types 1–6 (lbl_807476D0) by each
// attribute word's low byte (0 = skip). Anything else would jump to a garbage address.
bool AttribsOk(uint32_t attr, uint32_t n)
{
    if (!GuestOk(attr + n * 4u)) return false;
    for (uint32_t i = 0; i < n; i++)
        if ((Read32(attr + i * 4u) & 0xFF) > 6) return false;
    return true;
}

void CalcView(PPCContext& ctx, uint8_t* base, uint32_t pos, uint32_t nrm, uint32_t world, uint32_t attr, uint32_t n,
              uint32_t viewMtx, uint32_t resWord, uint32_t env)
{
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = pos;
    ctx.r[4] = nrm;
    ctx.r[5] = world;
    ctx.r[6] = attr;
    ctx.r[7] = n;
    ctx.r[8] = viewMtx;
    ctx.r[9] = resWord;
    ctx.r[10] = env;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, GameAddr(GA::CalcViewCpu));
    ctx = saved;
    s_calcViewCalls.fetch_add(1, std::memory_order_relaxed);
}

// Calls the game's envelope pass (fn_805AF500, run by ScnMdlSimple CalcWorld after the node
// pass). It runs the ResMdl "NodeMix" bytecode:
// - op 2 fills a scratch with World[node] · invModelMtx;
// - op 3 writes each skin-blend entry of World as a weighted sum of those.
// Without it, the blended (skinned) vertices keep the local player's pose.
// r3 World, r4 attribs (written), r5 &ResMdl, r6 NodeMix bytecode or 0.
void EnvelopeWorld(PPCContext& ctx, uint8_t* base, uint32_t world, uint32_t attr, uint32_t resWord, uint32_t nodeMix)
{
    PPCContext saved = ctx;
    ctx.r[1] -= 0x100;
    ctx.r[3] = world;
    ctx.r[4] = attr;
    ctx.r[5] = resWord;
    ctx.r[6] = nodeMix;
    ctx.lr = 0;
    ppc_call_indirect(ctx, base, GameAddr(GA::EnvelopeWorld));
    ctx = saved;
}

// --- Models this game has not drawn (yet), e.g. the other player's spin ball before you
// have jumped: found by name in the BRRES files of your own player models, and drawn from
// the ResMdl alone (rest pose, no replacement) until this game draws it itself.
// BRRES: "bres" header, u16 header size at +0xC → "root" block, ResDic at +8 → entry
// "3DModels(NW4R)" → ResDic of MDL0s. ResDic entries (16 bytes, entry 0 is the root):
// +8 s32 name, +0xC s32 data, both relative to the dict. ResMdl: +0xC s32 → its BRRES,
// +0x10 bytecode dict ("DrawOpa", "DrawXlu", "NodeMix", …), +0x4C ResMdlInfo (+0x1C
// numViewMtx). ResNode +0x70 model (rest) matrix, +0xA0 its inverse.
struct VirtualMdl
{
    uint32_t key = 0, resMdl = 0;   // resMdl 0: not found
    uint16_t n = 0, nWorld = 0;
    uint32_t opa = 0, xlu = 0;
};
std::map<uint32_t, VirtualMdl> s_virtual;   // by key
constexpr size_t kMaxVirtual = 64;
constexpr int kMaxVirtualScansPerFrame = 4;
std::vector<uint32_t> s_resFiles;
std::vector<uint32_t> s_resFileFrom;        // ResMdls already checked for their file
std::atomic<uint32_t> s_virtualDraws{ 0 };
std::atomic<uint32_t> s_forgotten{ 0 };     // cached draws dropped because the game deleted the model

bool ReadCStr(uint32_t a, std::string& out)
{
    out.clear();
    for (int i = 0; i < 64; i++)
    {
        if (!GuestOk(a + i)) return false;
        const uint8_t c = Read8(a + i);
        if (!c) return !out.empty();
        if (c < 0x20 || c > 0x7E) return false;
        out.push_back((char)c);
    }
    return false;
}

// Calls f(name, dataEa) for each entry of a ResDic; stops when f returns true.
template <class F> bool DicForEach(uint32_t dic, F f)
{
    if (!GuestOk(dic + 8)) return false;
    const uint32_t num = Read32(dic + 4);
    if (num == 0 || num > 1024) return false;
    std::string name;
    for (uint32_t i = 1; i <= num; i++)
    {
        const uint32_t e = dic + 8 + i * 0x10;
        if (!GuestOk(e + 0x10)) return false;
        const int32_t ns = (int32_t)Read32(e + 8), ds = (int32_t)Read32(e + 0xC);
        if (!ns || !ds || !ReadCStr(dic + (uint32_t)ns, name)) continue;
        if (f(name, dic + (uint32_t)ds)) return true;
    }
    return false;
}

void NoteResFile(uint32_t resMdl)
{
    if (!resMdl || std::find(s_resFileFrom.begin(), s_resFileFrom.end(), resMdl) != s_resFileFrom.end()) return;
    if (s_resFileFrom.size() < 64) s_resFileFrom.push_back(resMdl);
    if (!GuestOk(resMdl + 0x10)) return;
    const uint32_t file = resMdl + (uint32_t)(int32_t)Read32(resMdl + 0xC);
    if (!GuestOk(file + 0x10) || Read32(file) != 0x62726573u /* bres */) return;
    if (std::find(s_resFiles.begin(), s_resFiles.end(), file) == s_resFiles.end() && s_resFiles.size() < 16)
    {
        s_resFiles.push_back(file);
        LOG_INFO("[NET] puppets: model file {:08x} (from '{}')", file, ModelName(resMdl));
    }
}

uint32_t ByteCode(uint32_t resMdl, const char* want)
{
    uint32_t found = 0;
    DicForEach(resMdl + (uint32_t)(int32_t)Read32(resMdl + 0x10), [&](const std::string& n, uint32_t d) {
        if (n == want) found = d;
        return found != 0;
    });
    return found;
}

const VirtualMdl* ResolveVirtual(uint32_t key)
{
    auto it = s_virtual.find(key);
    if (it != s_virtual.end())
    {
        if (!it->second.resMdl) return nullptr;
        // Still the same model at that address? (Its name, read the way ModelName does.)
        const std::string nm = ReadModelName(it->second.resMdl);
        if (!nm.empty() && (Fnv1a(nm) & ~0xFu) == key) return &it->second;
        s_virtual.erase(it);   // moved (file reloaded): look it up again below
    }
    if (key & 0xFu) return nullptr;   // a second instance of a name: needs a local one
    // Keys come from the network. A peer sending made-up keys must not grow this cache or cost
    // many dictionary scans: a few new lookups per frame, and a bounded cache (misses go first).
    static uint32_t s_scanFrame = ~0u;
    static int s_scans = 0;
    if (s_scanFrame != s_frame)
    {
        s_scanFrame = s_frame;
        s_scans = 0;
    }
    if (s_scans >= kMaxVirtualScansPerFrame) return nullptr;
    s_scans++;
    if (s_virtual.size() >= kMaxVirtual)
        std::erase_if(s_virtual, [](const auto& kv) { return !kv.second.resMdl; });
    if (s_virtual.size() >= kMaxVirtual) return nullptr;
    VirtualMdl& v = s_virtual[key];
    v.key = key;
    for (uint32_t file : s_resFiles)
    {
        const uint32_t root = file + Read16(file + 0xC);
        if (!GuestOk(root + 0x10) || Read32(root) != 0x726F6F74u /* root */) continue;
        uint32_t models = 0;
        DicForEach(root + 8, [&](const std::string& n, uint32_t d) {
            if (n == "3DModels(NW4R)") models = d;
            return models != 0;
        });
        if (!models) continue;
        std::string hit;
        DicForEach(models, [&](const std::string& n, uint32_t d) {
            if ((Fnv1a(n) & ~0xFu) != key) return false;
            v.resMdl = d;
            hit = n;
            return true;
        });
        if (!v.resMdl) continue;
        const uint32_t n = Read32(v.resMdl + 0x4C + 0x1C);
        if (n == 0 || n > 256) { v.resMdl = 0; continue; }
        v.n = (uint16_t)n;
        v.nWorld = v.n;
        for (uint16_t id : BoneIds(v.resMdl))
            if (id < 1024) v.nWorld = std::max<uint16_t>(v.nWorld, (uint16_t)(id + 1));
        v.opa = ByteCode(v.resMdl, "DrawOpa");
        v.xlu = ByteCode(v.resMdl, "DrawXlu");
        static int s_virtualLogs = 0;   // a model found again after a reload logs again: cap it
        if (s_virtualLogs++ < 32)
            LOG_INFO("[NET] puppets: '{}' not drawn here yet: drawing it from its ResMdl {:08x} ({} matrices, {} nodes{}{})",
                 hit, v.resMdl, v.n, NodeAddrs(v.resMdl).size(), v.opa ? ", opa" : "", v.xlu ? ", xlu" : "");
        return &v;
    }
    return nullptr;
}

// Everything keyed by a guest address (ResMdl, ScnMdl, bytecode, replacement): a respawn or
// stage load frees those and reuses the memory, so a cached address can then point at
// unrelated data. A crash came from that: a stale model's NodeMix wrote garbage matrix
// attributes and CalcView jumped through them.
void ResetModelCaches()
{
    s_boneIds.clear();
    s_nodeAddrs.clear();
    s_names.clear();
    s_calls.clear();
    s_mdlByKey.clear();
    s_loggedMdls.clear();
    s_companionKeys.clear();
    s_companionShownPrev = false;
    s_replSnaps.clear();
    s_virtual.clear();
    s_resFiles.clear();
    s_resFileFrom.clear();
    s_built.clear();
    s_sceneSlots.clear();
    s_calcedLast.clear();
    s_playerMdls.clear();
}

// The game is deleting this model: forget every address into it. The spin ball and its effect
// are created and deleted with each spin, without a new body or stage, so ResetModelCaches
// does not cover them. A crash came from that: the other player was still spinning after our
// own effect was deleted, and the puppet was drawn with the freed model's replacement.
// Its puppet copies are drawn from the ResMdl (VirtualMdl) until the game makes the model again.
void ForgetModel(uint32_t scn)
{
    std::erase_if(s_calls, [&](const auto& kv) {
        if (kv.second.scn != scn) return false;
        s_replSnaps.erase((uint32_t)(kv.first >> 8));
        s_forgotten.fetch_add(1, std::memory_order_relaxed);
        return true;
    });
    std::erase_if(s_mdlByKey, [&](const auto& kv) { return kv.second.scn == scn; });
    std::erase_if(s_sceneSlots, [&](const auto& kv) { return kv.second.scn == scn; });
    std::erase_if(s_playerMdls, [&](const PlayerMdl& m) { return m.scn == scn; });
    std::erase_if(s_cands, [&](const Cand& c) { return c.scn == scn; });
    std::erase_if(s_drawLog, [&](const auto& d) { return d.first == scn; });
    std::erase(s_calcedLast, scn);
    s_loggedMdls.erase(scn);
    if (s_sonicScn == scn) s_sonicScn = 0;
}

// Cached-call entries for a virtual model (scn 0), one per pass it has, so anchors draw it.
void RegisterVirtual(const VirtualMdl& v)
{
    uint32_t r10 = 2;
    if (auto it = s_calls.find(((uint64_t)(s_playerMdls.empty() ? 0 : s_playerMdls.front().key) << 8) | 1);
        it != s_calls.end())
        r10 = it->second.r10;
    auto add = [&](uint8_t pass, uint32_t r7, uint32_t r8) {
        const uint64_t kp = ((uint64_t)v.key << 8) | pass;
        if (s_calls.count(kp) && s_calls[kp].scn) return;   // the game drew it: real arguments
        CachedCall c;
        c.resMdl = v.resMdl;
        c.r7 = r7;
        c.r8 = r8;
        c.r10 = r10;
        s_calls[kp] = c;
    };
    if (v.opa) add(1, v.opa, 0);
    if (v.xlu) add(2, 0, v.xlu);
}

// Builds puppet k's palettes for one model (once per frame; OPA and XLU share them).
const Built* Build(PPCContext& ctx, uint8_t* base, int k, const Puppet& p, const PlayerMdl& m, const CachedCall& call,
                   const M34& view)
{
    for (const Built& b : s_built)
        if (b.k == k && b.key == m.key) return b.ok ? &b : nullptr;
    s_built.push_back({ k, m.key, 0, 0, 0, 0, false });
    Built& b = s_built.back();

    const uint32_t n = m.n;
    const uint32_t worldSrc = Read32(m.scn + 0xEC);
    const uint32_t attrSrc = Read32(m.scn + 0xF0);
    if (!GuestOk(worldSrc) || !GuestOk(attrSrc)) { Fail("no world palette"); return nullptr; }
    const uint32_t nw = m.nWorld;
    const uint32_t world = Alloc(nw * 0x30u), viewMtx = Alloc(0x30), resWord = Alloc(4), attr = Alloc(nw * 4u);
    b.pos = Alloc(n * 0x30u);
    b.nrm = Read32(m.scn + 0xF8) ? Alloc(n * 0x24u) : 0;
    b.env = Read32(m.scn + 0xFC) ? Alloc(n * 0x30u) : 0;
    if (!world || !viewMtx || !resWord || !attr || !b.pos || (Read32(m.scn + 0xF8) && !b.nrm) || (Read32(m.scn + 0xFC) && !b.env))
    {
        Fail("puppet buffer full");
        return nullptr;
    }
    b.resWord = resWord;
    Write32(resWord, call.resMdl);
    WriteM34(viewMtx, view);

    // World palette: copy the local one, then pose it for this puppet.
    if (!GuestOk(worldSrc + nw * 0x30u) || !GuestOk(attrSrc + nw * 4u)) { Fail("palette out of range"); return nullptr; }
    std::memcpy(g_base + world, g_base + worldSrc, nw * 0x30u);
    std::memcpy(g_base + attr, g_base + attrSrc, nw * 4u);   // the envelope pass writes it
    const std::vector<uint16_t>& ids = BoneIds(call.resMdl);
    const M34 wr = FromPose(p.pose);
    if (p.bones.count && p.bones.modelKey == m.key && p.bones.count == ids.size())
    {
        for (size_t j = 0; j < ids.size(); j++)
        {
            if (ids[j] >= nw) continue;
            M34 l{};
            std::memcpy(l.m, p.bones.local[j], sizeof(l.m));
            if (l.m[0] == 0 && l.m[5] == 0 && l.m[10] == 0 && l.m[3] == 0 && l.m[7] == 0 && l.m[11] == 0) continue;
            WriteM34(world + ids[j] * 0x30u, Mul(wr, l));
        }
        // Skin-blend entries from the new bones (as CalcWorld does after its node pass).
        // With r6 = 0 the pass looks the NodeMix bytecode up in the ResMdl itself.
        uint32_t nodeMix = Read32(m.scn + 0x10C);
        if (!GuestOk(nodeMix)) nodeMix = 0;
        EnvelopeWorld(ctx, base, world, attr, resWord, nodeMix);
        s_boneBuilds.fetch_add(1, std::memory_order_relaxed);
        // How far the skin-blend entries moved from the local ones (0: the pass did nothing).
        float moved = 0;
        std::vector<bool> isBone(nw, false);
        for (uint16_t id : ids)
            if (id < nw) isBone[id] = true;
        for (uint32_t i = 0; i < n; i++)
        {
            if (isBone[i]) continue;
            M34 a{}, c{};
            if (ReadM34(world + i * 0x30u, a) && ReadM34(worldSrc + i * 0x30u, c)) moved = std::max(moved, MaxDiff(a, c));
        }
        s_envMoved.store(moved, std::memory_order_relaxed);
        s_envNodeMix.store(nodeMix, std::memory_order_relaxed);
    }
    else
    {
        if (m.n >= 32)
        {
            s_rigidBodyBuilds.fetch_add(1, std::memory_order_relaxed);
            s_rigidWhy.store(!p.bones.count ? 1u : p.bones.modelKey != m.key ? 2u : 3u, std::memory_order_relaxed);
        }
        // Other models: carry the local palette rigidly so its root lands where the sender
        // had it: World' = W_puppet · rel · World[0]⁻¹ · World.
        const float* rel = nullptr;
        for (int i = 0; i < p.bones.drawnCount && i < kNetMaxDrawn; i++)
            if (p.bones.drawnKeys[i] == m.key) rel = p.bones.drawnRel[i];
        M34 w0{}, w0Inv{}, r{};
        if (!rel || !ReadM34(worldSrc + RootEntry(m.scn, m.n) * 0x30u, w0) || !Pose_MtxInvert(w0, w0Inv))
        {
            Fail("no placement for a model");
            return nullptr;
        }
        std::memcpy(r.m, rel, sizeof(r.m));
        const M34 c = Mul(Mul(wr, r), w0Inv);
        for (uint32_t i = 0; i < n; i++)
        {
            M34 w{};
            if (!ReadM34(worldSrc + i * 0x30u, w)) continue;
            WriteM34(world + i * 0x30u, Mul(c, w));
        }
    }
    if (!AttribsOk(attr, n)) { Fail("bad matrix attributes"); return nullptr; }
    CalcView(ctx, base, b.pos, b.nrm, world, attr, n, viewMtx, resWord, b.env);
    b.ok = true;
    return &b;
}

// Keys: ResMdl name hash with the low 4 bits replaced by the instance index among same-name
// models, ordered by root X in player space (left/right eyes share a mesh).
void AssignKeys(const NetPose& local)
{
    M34 wlInv{};
    const bool inv = Pose_MtxInvert(FromPose(local), wlInv);
    struct K { size_t idx; uint32_t hash; float x; };
    std::vector<K> ks;
    for (size_t i = 0; i < s_playerMdls.size(); i++)
    {
        const PlayerMdl& m = s_playerMdls[i];
        const std::string& name = ModelName(Read32(m.scn + 0xE8));
        const uint32_t hash = name.empty() ? (0x1000u | m.n) * 2654435761u : Fnv1a(name);
        M34 w0{};
        float x = 0;
        if (inv && ReadM34(Read32(m.scn + 0xEC) + RootEntry(m.scn, m.n) * 0x30u, w0)) x = Mul(wlInv, w0).m[3];
        ks.push_back({ i, hash, x });
    }
    std::stable_sort(ks.begin(), ks.end(), [](const K& a, const K& b) { return a.hash != b.hash ? a.hash < b.hash : a.x < b.x; });
    for (size_t i = 0; i < ks.size(); i++)
    {
        uint32_t inst = 0;
        for (size_t j = i; j > 0 && ks[j - 1].hash == ks[i].hash; j--) inst++;
        s_playerMdls[ks[i].idx].key = (ks[i].hash & ~0xFu) | (inst & 0xFu);
    }
}

// Palettes for a virtual model: rest pose placed where the sender had its root, then the
// game's envelope pass and CalcView, as for a local one.
const Built* BuildVirtual(PPCContext& ctx, uint8_t* base, int k, const Puppet& p, const VirtualMdl& v, const M34& view)
{
    for (const Built& b : s_built)
        if (b.k == k && b.key == v.key) return b.ok ? &b : nullptr;
    s_built.push_back({ k, v.key, 0, 0, 0, 0, false });
    Built& b = s_built.back();
    const float* rel = nullptr;
    for (int i = 0; i < p.bones.drawnCount && i < kNetMaxDrawn; i++)
        if (p.bones.drawnKeys[i] == v.key) rel = p.bones.drawnRel[i];
    const std::vector<uint32_t>& nodes = NodeAddrs(v.resMdl);
    const std::vector<uint16_t>& ids = BoneIds(v.resMdl);
    M34 r{}, m0{}, m0Inv{};
    if (!rel || nodes.empty() || nodes.size() != ids.size() || !ReadM34(nodes[0] + 0x70, m0) ||
        !Pose_MtxInvert(m0, m0Inv))
    {
        Fail("virtual model: no placement");
        return nullptr;
    }
    const uint32_t nw = v.nWorld, n = v.n;
    const uint32_t world = Alloc(nw * 0x30u), attr = Alloc(nw * 4u), viewMtx = Alloc(0x30), resWord = Alloc(4);
    b.pos = Alloc(n * 0x30u);
    b.nrm = Alloc(n * 0x24u);
    b.env = Alloc(n * 0x30u);
    if (!world || !attr || !viewMtx || !resWord || !b.pos || !b.nrm || !b.env)
    {
        Fail("puppet buffer full");
        return nullptr;
    }
    std::memset(g_base + world, 0, nw * 0x30u);
    std::memset(g_base + attr, 0, nw * 4u);
    b.resWord = resWord;
    Write32(resWord, v.resMdl);
    WriteM34(viewMtx, view);
    std::memcpy(r.m, rel, sizeof(r.m));
    const M34 c = Mul(Mul(FromPose(p.pose), r), m0Inv);
    for (size_t j = 0; j < nodes.size(); j++)
    {
        M34 mj{};
        if (ids[j] < nw && ReadM34(nodes[j] + 0x70, mj)) WriteM34(world + ids[j] * 0x30u, Mul(c, mj));
    }
    EnvelopeWorld(ctx, base, world, attr, resWord, 0);   // r6 0: looks NodeMix up itself
    if (!AttribsOk(attr, n)) { Fail("virtual model: bad matrix attributes"); return nullptr; }
    CalcView(ctx, base, b.pos, b.nrm, world, attr, n, viewMtx, resWord, b.env);
    b.ok = true;
    return &b;
}


// Frame end: the models attached to the player are the body plus any model whose root is
// within 1.5× the body's own bone extent of the player position (no unit guesses).
void PickPlayerModels(const NetPose& local)
{
    s_playerMdls.clear();
    if (s_sonicScn && GuestOk(s_sonicScn + 0x100))
    {
        const uint16_t bn = Read16(s_sonicScn + 0x102);
        const uint32_t world = Read32(s_sonicScn + 0xEC);
        if (bn >= 1 && bn <= 256 && GuestOk(world))
        {
            s_playerMdls.push_back(MakeMdl(s_sonicScn, bn));
            float ext2 = 0;
            for (uint32_t i = 0; i < bn; i++)
            {
                float d2 = 0;
                for (int a = 0; a < 3; a++)
                {
                    const float d = RdF(world + i * 0x30 + 4 * (a * 4 + 3)) - local.pos[a];
                    d2 += d * d;
                }
                if (std::isfinite(d2)) ext2 = std::max(ext2, d2);
            }
            const float lim2 = ext2 * 1.5f * 1.5f;
            for (const Cand& c : s_cands)
            {
                if (c.scn == s_sonicScn) continue;
                float d2 = 0;
                for (int a = 0; a < 3; a++)
                {
                    const float d = c.t[a] - local.pos[a];
                    d2 += d * d;
                }
                if (d2 > lim2) continue;
                if (std::any_of(s_playerMdls.begin(), s_playerMdls.end(), [&](const PlayerMdl& m) { return m.scn == c.scn; }))
                    continue;
                // Near the player is not enough: rings, dash panels, benches and enemies pass the
                // distance test. Sonic's own models are chr_* (body, eyelids, mouth, ball) and
                // eff_sonic* (spin, boost).
                const std::string name = ModelName(Read32(c.scn + 0xE8));
                if (name.rfind("chr_", 0) != 0 && name.rfind("eff_sonic", 0) != 0) continue;
                s_playerMdls.push_back(MakeMdl(c.scn, c.n));
                if (s_playerMdls.size() >= 12) break;
            }
        }
    }
    s_calcedLast.clear();
    s_sceneSlots.clear();
    for (const Cand& c : s_cands)
    {
        s_calcedLast.push_back(c.scn);
        if (c.n < 8 || std::any_of(s_playerMdls.begin(), s_playerMdls.end(), [&](const PlayerMdl& m) { return m.scn == c.scn; }))
            continue;
        if (s_sceneSlots.size() >= 512) continue;
        const PlayerMdl sm = MakeMdl(c.scn, c.n);
        s_sceneSlots[sm.view0] = sm;
        s_sceneSlots[sm.view1] = sm;
    }
    s_cands.clear();
    AssignKeys(local);
    for (const PlayerMdl& m : s_playerMdls)
        if (s_loggedMdls.size() < 64 && !s_loggedMdls.count(m.scn))
        {
            s_loggedMdls[m.scn] = m.n;
            LOG_INFO("[NET] puppets: player model {:08x} '{}' ({} matrices, {} bones, key {:08x})", m.scn,
                     ModelName(Read32(m.scn + 0xE8)), m.n, BoneIds(Read32(m.scn + 0xE8)).size(), m.key);
        }
    for (const PlayerMdl& m : s_playerMdls)
    {
        s_mdlByKey[m.key] = m;
        NoteResFile(Read32(m.scn + 0xE8));
    }
    s_playerMdlCount.store((uint32_t)s_playerMdls.size(), std::memory_order_relaxed);
}

// Frame end: the local body's bones relative to the player, for sending.
void ReadLocalBones(const NetPose& local)
{
    s_localBonesOk = false;
    NetBonePose& b = s_localBones;
    b.count = 0;
    b.drawnCount = s_drawnCountNow;
    std::memcpy(b.drawnKeys, s_drawnKeysNow, sizeof(b.drawnKeys));
    std::memcpy(b.drawnRel, s_drawnRelNow, sizeof(b.drawnRel));
    std::memcpy(b.drawnVis, s_drawnVisNow, sizeof(b.drawnVis));
    if (s_playerMdls.empty()) return;
    const PlayerMdl& body = s_playerMdls.front();
    const std::vector<uint16_t>& ids = BoneIds(Read32(body.scn + 0xE8));
    if (ids.empty() || ids.size() > (size_t)kNetMaxBones) return;
    const uint32_t world = Read32(body.scn + 0xEC);
    M34 wl = FromPose(local), wlInv{};
    static bool s_loggedFail = false, s_loggedTable = false;
    if (!GuestOk(world) || !Pose_MtxInvert(wl, wlInv))
    {
        if (!s_loggedFail)
        {
            s_loggedFail = true;
            LOG_INFO("[NET] bones: {} (world {:08x})", GuestOk(world) ? "player transform not invertible" : "bad palette", world);
        }
        return;
    }
    uint32_t usable = 0;
    for (size_t j = 0; j < ids.size(); j++)
    {
        M34 w{};
        // Nodes without their own palette entry (id past the palette): sent as zero, skipped
        // by the receiver too.
        if (ids[j] >= body.nWorld || !ReadM34(world + ids[j] * 0x30u, w))
        {
            std::memset(b.local[j], 0, sizeof(b.local[j]));
            continue;
        }
        const M34 l = Mul(wlInv, w);
        std::memcpy(b.local[j], l.m, sizeof(l.m));
        usable++;
    }
    if (!s_loggedTable)
    {
        s_loggedTable = true;
        std::string t;
        for (uint16_t id : ids) t += std::format(" {}", id);
        LOG_INFO("[NET] bones: body {:08x} palette {} · {} nodes, {} with a palette entry · mtxIDs:{}", body.scn,
                 body.n, ids.size(), usable, t);
    }
    if (!usable) return;
    b.modelKey = body.key;
    b.count = (uint16_t)ids.size();
    s_localBonesOk = true;
    s_boneCount.store(b.count, std::memory_order_relaxed);
}

} // namespace

bool NetPuppet_IsCharacterModel(uint32_t scn)
{
    return GuestOk(scn + 0x100) && ModelName(Read32(scn + 0xE8)).rfind("chr_", 0) == 0;
}

void NetPuppet_OnCalcWorld(uint32_t scn)
{
    if (!s_enabled || s_cands.size() >= 256 || (scn & 3) || !GuestOk(scn + 0x100)) return;
    const uint16_t n = Read16(scn + 0x102);
    if (n == 0 || n > 256) return;
    const uint32_t world = Read32(scn + 0xEC);
    if (!GuestOk(world) || !GuestOk(Read32(scn + 0xF4))) return;
    Cand c;
    c.scn = scn;
    c.n = n;
    for (int a = 0; a < 3; a++)
    {
        c.t[a] = RdF(world + 4 * (a * 4 + 3));
        if (!std::isfinite(c.t[a])) return;
    }
    s_cands.push_back(c);
}

bool NetPuppet_TakeView(PoseMtx3x4& view)
{
    if (!s_hookViewOk) return false;
    view = s_hookView;
    return true;
}

bool NetPuppet_LocalBones(NetBonePose& out)
{
    if (!s_localBonesOk && !s_localBones.drawnCount) return false;
    out = s_localBones;
    return true;
}

void NetPuppet_OnFrame(uint32_t sonicScn, uint32_t bodyEa, const NetPuppetTarget* targets, int count)
{
    s_frame++;
    s_allocOff = 0;
    s_built.clear();
    // Anchor per pass: the biggest local player model drawn in it last frame.
    std::fill(std::begin(s_anchorN), std::end(s_anchorN), (uint16_t)0);
    for (uint64_t kp : s_curDrawnKP)
    {
        auto mi = s_mdlByKey.find((uint32_t)(kp >> 8));
        if (mi != s_mdlByKey.end()) s_anchorN[kp & 3] = std::max(s_anchorN[kp & 3], mi->second.n);
    }
    {
        // Which local player models were drawn (and whether CalcWorld ran): logged on change.
        static std::string s_lastSet;
        static int s_setLogs = 0;
        std::string set;
        for (const auto& [scn, calced] : s_drawLog)
            set += std::format(" {}{}", ModelName(Read32(scn + 0xE8)), calced ? "" : "(stale)");
        if (set != s_lastSet && s_setLogs < 60)
        {
            s_setLogs++;
            LOG_INFO("[NET] my drawn models:{}{}", set.empty() ? " none" : set,
                     s_sceneViews.load() ? std::format(" · scene camera used {}x", s_sceneViews.load()) : "");
        }
        s_lastSet = std::move(set);
        bool bodyStale = false, bodyShown = false;
        for (const auto& [scn, calced] : s_drawLog)
        {
            if (scn == s_sonicScn && !calced) bodyStale = true;
            if (scn == s_sonicScn && calced) bodyShown = true;
        }
        s_companionShownPrev = false;
        for (const auto& [scn, calced] : s_drawLog)
        {
            uint32_t key = 0;
            for (const PlayerMdl& pm : s_playerMdls)
                if (pm.scn == scn) key = pm.key;
            if (!key || !calced) continue;
            if (bodyShown && std::find(s_companionKeys.begin(), s_companionKeys.end(), key) == s_companionKeys.end() &&
                s_companionKeys.size() < 16)
                s_companionKeys.push_back(key);
            if (std::find(s_companionKeys.begin(), s_companionKeys.end(), key) != s_companionKeys.end())
                s_companionShownPrev = true;
        }
        for (const auto& [scn, calced] : s_drawLog)   // a hidden body draw is an anchor too
        {
            if (scn == s_sonicScn) s_companionShownPrev = true;
        }
        static int s_diagLogs = 0;
        if (bodyStale && !s_puppets.empty() && s_diagLogs < 30 && (s_frame % 10) == 0)
        {
            s_diagLogs++;
            LOG_INFO("[NET] balled frame: view {} · anchors {} · ghost body wanted {}, no cached call {}, build failed {}, "
                     "drawn {} (at a scene model {}) · view from a {}-matrix model · scene view error so far {:.3f}{}",
                     s_hookViewOk ? "ok" : "none", s_bodyDiag.anchors, s_bodyDiag.wanted, s_bodyDiag.noCall,
                     s_bodyDiag.noBuild, s_bodyDiag.drawn, s_bodyDiag.drawnAtScene, s_hookViewN, s_sceneViewErr.load(),
                     s_lastFail.empty() ? "" : " · last failure: " + s_lastFail);
        }
        s_bodyDiag = {};
        s_drawLog.clear();
    }
    s_prevDrawnKP.swap(s_curDrawnKP);
    s_curDrawnKP.clear();
    s_doneKP.clear();
    s_hookViewOk = false;
    s_hookViewN = 0;
    s_drawsLastFrame.store(s_drawsThisFrame, std::memory_order_relaxed);
    s_drawsThisFrame = 0;
    if (!s_enabled)
    {
        s_drawnCountNow = 0;
        return;
    }

    if (sonicScn && sonicScn != s_sonicScn)
        LOG_INFO("[NET] puppets: Sonic model {:08x} ({} matrices)", sonicScn, Read16(sonicScn + 0x102));
    // A new body (respawn, stage load; the player is lost in between, body 0) or a new Sonic
    // model: the old models may be freed.
    if (bodyEa != s_bodyEa || (sonicScn && s_sonicScn && sonicScn != s_sonicScn))
    {
        LOG_INFO("[NET] puppets: player body {:08x} -> {:08x}, Sonic model {:08x} -> {:08x}: model caches cleared",
                 s_bodyEa, bodyEa, s_sonicScn, sonicScn ? sonicScn : s_sonicScn);
        ResetModelCaches();
        // The old Sonic model may be freed too: wait for this frame's (or a later) pick.
        if (bodyEa != s_bodyEa) s_sonicScn = 0;
    }
    if (sonicScn) s_sonicScn = sonicScn;
    s_bodyEa = bodyEa;
    if (!bodyEa)
    {
        s_puppets.clear();
        s_ghostHistory.clear();
        s_playerMdls.clear();
        s_cands.clear();
        s_localBonesOk = false;
        s_localBones.drawnCount = 0;
        s_drawnCountNow = 0;
        s_puppetCount.store(0, std::memory_order_relaxed);
        return;
    }
    NetPose me{};
    ReadBodyPose(bodyEa, me);
    ReadLocalBones(me);   // uses this frame's models and drawn keys
    s_drawnCountNow = 0;
    PickPlayerModels(me);

    const int64_t now = NowMs();
    const float dt = s_lastMs ? (float)std::clamp<int64_t>(now - s_lastMs, 0, 200) : 0.0f;
    s_lastMs = now;

    // Targets for this frame (+ the ghost: your own pose from a second ago).
    std::map<uint32_t, const NetPuppetTarget*> want;
    for (int i = 0; i < count; i++) want[targets[i].id] = &targets[i];
    static NetPuppetTarget ghost;   // static: small fiber stacks
    if (s_ghost)
    {
        s_ghostHistory.push_back({ now, me, s_localBones });
        s_ghostHistory.back().bones.seq = s_frame;
        if (!s_localBonesOk) s_ghostHistory.back().bones.count = 0;
        while (s_ghostHistory.size() > 2 && s_ghostHistory[1].ms <= now - kGhostDelayMs) s_ghostHistory.pop_front();
        if (now - s_ghostHistory.front().ms >= kGhostDelayMs / 2)
        {
            ghost.id = kGhostId;
            ghost.color = Netplay_LocalColor();   // the ghost is you
            ghost.pose = s_ghostHistory.front().pose;
            ghost.bones = s_ghostHistory.front().bones;
            want[kGhostId] = &ghost;
        }
    }

    std::erase_if(s_puppets, [&](const auto& kv) { return !want.count(kv.first); });
    const float a = 1.0f - std::exp(-dt / 30.0f);   // ~30 ms smoothing over 60 Hz updates
    uint32_t withBones = 0;
    for (auto& [id, t] : want)
    {
        if (s_puppets.size() >= (size_t)kMaxPuppets && !s_puppets.count(id)) continue;
        Puppet& p = s_puppets[id];
        p.id = id;
        p.color = t->color;
        InterpolateBones(p, t->bones, now);
        if (p.bones.count) withBones++;
        // A respawn or teleport: a jump far beyond this player's usual move per update. Snap
        // instead of gliding across the level.
        // A pose that went non-finite never recovers by smoothing (NaN + anything = NaN): snap.
        bool snap = p.fresh || !PoseFinite(p.pose) || !std::isfinite(p.stepAvg);
        if (!std::isfinite(p.stepAvg)) p.stepAvg = 0;
        float step2 = 0;
        for (int i = 0; i < 3; i++) step2 += (t->pose.pos[i] - p.lastTarget[i]) * (t->pose.pos[i] - p.lastTarget[i]);
        const float step = std::sqrt(step2);
        if (!p.fresh && step > 0)
        {
            if (step > std::max(kSnapMinDist, p.stepAvg * 10.0f)) snap = true;
            else p.stepAvg = p.stepAvg * 0.9f + step * 0.1f;
        }
        std::memcpy(p.lastTarget, t->pose.pos, sizeof(p.lastTarget));
        if (snap)
        {
            p.pose = t->pose;
            Orthonormalize(p.pose.rot);
            p.fresh = false;
            continue;
        }
        for (int i = 0; i < 3; i++) p.pose.pos[i] += (t->pose.pos[i] - p.pose.pos[i]) * a;
        // Shortest-arc turn: blending the elements collapsed the matrix on an instant 180°.
        float target[9];
        std::memcpy(target, t->pose.rot, sizeof(target));
        Orthonormalize(target);
        netmath::SlerpRot(p.pose.rot, target, a);
    }
    s_puppetCount.store((uint32_t)s_puppets.size(), std::memory_order_relaxed);
    s_remoteBones.store(withBones, std::memory_order_relaxed);
    for (const auto& [id, p] : s_puppets)
        for (int i = 0; i < p.bones.drawnCount && i < kNetMaxDrawn; i++)
            if (!s_mdlByKey.count(p.bones.drawnKeys[i]))
                if (const VirtualMdl* v = ResolveVirtual(p.bones.drawnKeys[i])) RegisterVirtual(*v);
    static int64_t s_lastLogMs = 0;
    if (!s_puppets.empty() && now - s_lastLogMs >= 5000)
    {
        s_lastLogMs = now;
        LOG_INFO("[NET] {}", NetPuppet_DebugLine());
    }
}

std::string NetPuppet_DebugLine()
{
    if (!s_enabled) return "puppets: off (SCR_NET_PUPPETS=0)";
    std::lock_guard lk(s_failMu);
    return std::format("puppets: {} ({} with bones){} · drawn {} last frame · my bones {} · player models {} · "
                       "their draws {} / hook {} · CalcView {} · view: entry-0 error {:.3f}, bones disagree {}, "
                       "entry-0 fallbacks {} · material-snapshot draws {} · not-drawn-here draws {} · deleted-model draws dropped {} · body builds: bones {} / rigid {} (why {}) · skin pass NodeMix {:08x} "
                       "moved {:.3f}{}{}",
                       s_puppetCount.load(), s_remoteBones.load(), s_ghost ? " · ghost on" : "",
                       s_drawsLastFrame.load(), s_boneCount.load(), s_playerMdlCount.load(), s_sonicDrawCalls.load(),
                       s_hookCalls.load(), s_calcViewCalls.load(), s_viewEntry0Err.load(), s_viewDisagree.load(),
                       s_viewFromEntry0.load(), s_snapDraws.load(), s_virtualDraws.load(), s_forgotten.load(), s_boneBuilds.load(), s_rigidBodyBuilds.load(), s_rigidWhy.load(),
                       s_envNodeMix.load(), s_envMoved.load(), s_lastFail.empty() ? "" : " · last failure: ",
                       s_lastFail);
}

// Draws the puppets' models for one pass after a local draw. curKey: the local player
// model just drawn (0: a scene model). Its puppet copies go now; models this game is not
// drawing (last frame) go at an anchor draw.
void DrawPuppets(PPCContext& ctx, uint8_t* base, uint8_t pass, uint32_t curKey, bool anchor)
{
    if (anchor) s_bodyDiag.anchors++;
    const uint32_t bodyKey = s_playerMdls.empty() ? 0 : s_playerMdls.front().key;
    int k = 0;
    for (auto& [id, p] : s_puppets)
    {
        if (k >= kMaxPuppets) break;
        const int slot = k++;
        // Models this puppet drew; without that information, its body.
        uint32_t keys[kNetMaxDrawn];
        int nk = 0;
        for (int i = 0; i < p.bones.drawnCount && i < kNetMaxDrawn; i++) keys[nk++] = p.bones.drawnKeys[i];
        if (!nk && !s_playerMdls.empty()) keys[nk++] = s_playerMdls.front().key;
        for (int i = 0; i < nk * 4; i++)
        {
            // The same model and pass as the local draw just made; or, at an anchor, every pass
            // the model has cached arguments for that this game did not draw last frame (the
            // anchor's own pass may differ: scene models are mostly opa + xlu, the body opa only).
            const int ki = i / 4, kpass = i % 4;
            uint64_t kp;
            if (keys[ki] == curKey)
            {
                if (kpass != pass) continue;
                kp = ((uint64_t)keys[ki] << 8) | pass;
            }
            else
            {
                if (!anchor) continue;
                kp = ((uint64_t)keys[ki] << 8) | (uint64_t)kpass;
                if (!s_calls.count(kp)) continue;
                // No "the game draws it itself later" wait: that came from last frame and was
                // wrong on the frame you ball up or uncurl. Whichever anchor comes first this
                // frame draws it (once: s_doneKP); all anchors share the character's lighting.
            }
            const bool isBody = keys[ki] == bodyKey;
            if (isBody) s_bodyDiag.wanted++;
            const uint64_t doneKey = kp | ((uint64_t)slot << 40);
            if (std::find(s_doneKP.begin(), s_doneKP.end(), doneKey) != s_doneKP.end()) continue;
            s_doneKP.push_back(doneKey);
            auto ci = s_calls.find(kp);
            auto mi = s_mdlByKey.find(keys[ki]);
            const Built* b = nullptr;
            if (ci != s_calls.end() && !ci->second.scn)
            {
                // Not drawn by this game yet: from the ResMdl (see VirtualMdl).
                auto vi = s_virtual.find(keys[ki]);
                if (vi == s_virtual.end() || !vi->second.resMdl || vi->second.resMdl != ci->second.resMdl) continue;
                b = BuildVirtual(ctx, base, slot, p, vi->second, s_hookView);
                if (b) s_virtualDraws.fetch_add(1, std::memory_order_relaxed);
            }
            else
            {
                if (ci == s_calls.end() || mi == s_mdlByKey.end())   // not seen locally yet
                {
                    if (isBody) s_bodyDiag.noCall++;
                    continue;
                }
                if (ci->second.scn != mi->second.scn || Read32(mi->second.scn + 0xE8) != ci->second.resMdl)
                    continue;   // that model was replaced since its arguments were cached
                b = Build(ctx, base, slot, p, mi->second, ci->second, s_hookView);
            }
            if (!b)
            {
                if (isBody) s_bodyDiag.noBuild++;
                continue;
            }
            // Last line of defence: a replacement or vis array outside guest RAM would crash
            // the game's draw.
            if (const uint32_t r = ci->second.r9; r && (!GuestOk(r + kReplSize) || (Read32(r + 4) && !ReplVis(r))))
            {
                Fail("bad replacement");
                continue;
            }
            if (isBody) { s_bodyDiag.drawn++; if (!curKey) s_bodyDiag.drawnAtScene++; }
            // This puppet's node visibility for the draw (the flags are shared with the local model).
            const uint8_t* vis = nullptr;
            for (int d = 0; d < p.bones.drawnCount && d < kNetMaxDrawn; d++)
                if (p.bones.drawnKeys[d] == keys[ki]) vis = p.bones.drawnVis[d];
            const std::vector<uint32_t>& nodes = NodeAddrs(ci->second.resMdl);
            uint32_t savedFlags[kNetMaxBones];
            const size_t nv = vis ? std::min(nodes.size(), (size_t)kNetMaxBones) : 0;
            for (size_t j = 0; j < nv; j++)
            {
                savedFlags[j] = Read32(nodes[j] + 0x14);
                const bool on = (vis[j / 8] >> (j % 8)) & 1;
                Write32(nodes[j] + 0x14, on ? (savedFlags[j] | kNodeVisible) : (savedFlags[j] & ~kNodeVisible));
            }
            // The local draw's replacement may hide nodes (your body during the spin ball): give
            // the puppet a copy whose vis array holds its own visibility.
            uint32_t repl = ci->second.r9;
            if (const uint32_t snap = s_matSnap ? PuppetRepl(keys[ki], repl, vis, nodes) : 0)
            {
                repl = snap;
                s_snapDraws.fetch_add(1, std::memory_order_relaxed);
            }
            else if (vis && ReplVis(repl) && GuestOk(repl + kReplSize))
            {
                const uint32_t copy = Alloc(kReplSize), arr = Alloc(kVisArrayBytes);
                if (copy && arr)
                {
                    std::memcpy(g_base + copy, g_base + repl, kReplSize);
                    std::memcpy(g_base + arr, g_base + ReplVis(repl), kVisArrayBytes);
                    for (size_t j = 0; j < nodes.size() && j < (size_t)kNetMaxBones; j++)
                        if (const uint32_t id = NodeId(nodes[j]); id < kVisArrayBytes)
                            g_base[arr + id] = (vis[j / 8] >> (j % 8)) & 1;
                    Write32(copy + 4, arr);
                    repl = copy;
                }
            }
            ctx.r[3] = b->resWord;
            ctx.r[4] = b->pos;
            ctx.r[5] = b->nrm;
            ctx.r[6] = b->env;
            ctx.r[7] = ci->second.r7;
            ctx.r[8] = ci->second.r8;
            ctx.r[9] = repl;
            ctx.r[10] = ci->second.r10;
            const uint32_t tint = PuppetTint(p.color);
            if (tint) WriteBp(kBpHostTint, tint);
            PPC_ORIGINAL(DrawResMdlDirectly);
            if (tint) WriteBp(kBpHostTint, 0);
            for (size_t j = 0; j < nv; j++) Write32(nodes[j] + 0x14, savedFlags[j]);
            s_drawsThisFrame++;
        }
    }
}

// nw4r DrawResMdlDirectly — see the top of this file.
PPC_OVERRIDE(DrawResMdlDirectly)
{
    s_hookCalls.fetch_add(1, std::memory_order_relaxed);
    const uint32_t r4 = ctx.r[4];
    const PlayerMdl* mdl = nullptr;
    if (s_enabled && s_bodyEa && r4)
        for (const PlayerMdl& m : s_playerMdls)
            if (r4 == m.view0 || r4 == m.view1) { mdl = &m; break; }
    if (!mdl)
    {
        // A scene model drawn with the main camera (its own ViewPos slot): a camera source when
        // no player model is drawn (spin ball), and an anchor for puppet models this game is
        // not drawing itself.
        auto si = (s_enabled && r4 && !s_puppets.empty()) ? s_sceneSlots.find(r4) : s_sceneSlots.end();
        if (si == s_sceneSlots.end())
        {
            PPC_ORIGINAL(DrawResMdlDirectly);
            return;
        }
        if (!s_hookViewOk)
        {
            M34 v{};
            if (ViewFrom(si->second, r4, v, false) && RigidRot(v))   // two agreeing bones only
            {
                s_hookView = v;
                s_hookViewOk = true;
                s_hookViewN = 1;   // a player model's view replaces it
                s_sceneViews.fetch_add(1, std::memory_order_relaxed);
            }
        }
        const uint8_t scenePass = (uint8_t)((ctx.r[7] ? 1 : 0) | (ctx.r[8] ? 2 : 0));
        uint32_t savedS[8];
        for (int i = 0; i < 8; i++) savedS[i] = ctx.r[3 + i];
        PPC_ORIGINAL(DrawResMdlDirectly);
        // Only when this game drew none of its own player models last frame: a scene draw can be
        // in a pass that never reaches the screen (reflection, depth).
        if (s_hookViewOk && !s_companionShownPrev) DrawPuppets(ctx, base, scenePass, 0, true);
        for (int i = 0; i < 8; i++) ctx.r[3 + i] = savedS[i];
        return;
    }

    // A local player model: remember what it was drawn with, and which models were drawn.
    s_sonicDrawCalls.fetch_add(1, std::memory_order_relaxed);
    const PlayerMdl m = *mdl;
    const uint8_t pass = (uint8_t)((ctx.r[7] ? 1 : 0) | (ctx.r[8] ? 2 : 0));
    CachedCall call;
    call.scn = m.scn;
    call.resMdl = GuestOk(ctx.r[3]) ? Read32(ctx.r[3]) : 0;
    call.r7 = ctx.r[7];
    call.r8 = ctx.r[8];
    call.r9 = ctx.r[9];
    call.r10 = ctx.r[10];
    const bool calced = Calced(m.scn);
    // Cache the arguments of shown draws only: a stale (hidden) draw's may hide the model.
    // Never cache a draw with nw4r DRAWMODE_IGNORE_MATERIAL (r10 & 4): the body's second draw
    // each frame re-draws the mesh with whatever material is loaded, so a puppet drawn with it
    // took the look of the previous draw (your ball: cyan; the spin effect: white).
    if (calced && call.resMdl && call.resMdl == Read32(m.scn + 0xE8) && !(call.r10 & 4))
    {
        s_calls[((uint64_t)m.key << 8) | pass] = call;
        if (s_matSnap && !s_puppets.empty()) SnapRepl(m.key, call.r9);
    }
    if (m.scn == s_sonicScn)
    {
        // Log the body's draw arguments when they change (first 40), shown vs stale.
        static std::string s_lastArgs;
        static int s_argLogs = 0;
        std::string a = std::format("pass {} r7 {:08x} r8 {:08x} r9 {:08x} {}", pass, ctx.r[7], ctx.r[8], ctx.r[9],
                                    calced ? "shown" : "stale");
        if (const uint32_t rp = ctx.r[9]; rp && GuestOk(rp + kReplSize))
        {
            a += " repl";
            for (uint32_t o = 0; o < kReplSize; o += 4) a += std::format(" {:08x}", Read32(rp + o));
            if (const uint32_t va = ReplVis(rp))
            {
                int on = 0;
                for (uint32_t id = 0; id < 78; id++) on += Read8(va + id) != 0;
                a += std::format(" vis-on {}", on);
            }
        }
        if (a != s_lastArgs && s_argLogs < 40)
        {
            s_argLogs++;
            LOG_INFO("[NET] body draw: {}", a);
        }
        s_lastArgs = std::move(a);
    }
    if (std::none_of(s_drawLog.begin(), s_drawLog.end(), [&](const auto& d) { return d.first == m.scn; }))
        s_drawLog.push_back({ m.scn, calced });
    // A model whose CalcWorld did not run is not shown by the game (its palettes are stale:
    // the body during the spin ball). Don't report it as drawn.
    if (calced && s_drawnCountNow < kNetMaxDrawn &&
        std::find(s_drawnKeysNow, s_drawnKeysNow + s_drawnCountNow, m.key) == s_drawnKeysNow + s_drawnCountNow)
    {
        // Root relative to the player, so the receiver can place it (eyes on the head …).
        NetPose me{};
        ReadBodyPose(s_bodyEa, me);
        M34 wlInv{}, w0{};
        if (Pose_MtxInvert(FromPose(me), wlInv) && ReadM34(Read32(m.scn + 0xEC) + RootEntry(m.scn, m.n) * 0x30u, w0))
        {
            const M34 rel = Mul(wlInv, w0);
            std::memcpy(s_drawnRelNow[s_drawnCountNow], rel.m, sizeof(rel.m));
            ReadVis(Read32(m.scn + 0xE8), ctx.r[9], s_drawnVisNow[s_drawnCountNow]);
            // Log visibility changes of the body (a few times), to confirm how models hide.
            if (m.scn == s_sonicScn)
            {
                static int s_visLogs = 0;
                static int s_lastVisible = -1;
                int visible = 0;
                for (int i = 0; i < kNetMaxBones; i++) visible += (s_drawnVisNow[s_drawnCountNow][i / 8] >> (i % 8)) & 1;
                if (visible != s_lastVisible && s_visLogs < 20)
                {
                    s_visLogs++;
                    LOG_INFO("[NET] body visible nodes: {} -> {}", s_lastVisible, visible);
                }
                s_lastVisible = visible;
            }
            s_drawnKeysNow[s_drawnCountNow++] = m.key;
        }
    }
    // Camera: from multi-matrix models only (a 1-matrix one at the feet is drawn offset),
    // the largest seen so far this frame.
    // A stale model (no CalcWorld, e.g. your body during the spin ball) has ViewPos from an
    // older camera: that put puppets where the camera was at take-off, off screen.
    if (calced && m.n >= 2 && m.n > s_hookViewN)
    {
        M34 v{};
        if (ViewFrom(m, r4, v) && RigidRot(v))
        {
            if (s_hookViewOk && s_hookViewN == 1)   // replacing a scene-model view: how far off was it?
                s_sceneViewErr.store(std::max(s_sceneViewErr.load(std::memory_order_relaxed), MaxDiff(v, s_hookView)),
                                     std::memory_order_relaxed);
            s_hookView = v;
            s_hookViewOk = true;
            s_hookViewN = m.n;
        }
    }
    if (!s_hookViewOk && !s_playerMdls.empty() && Calced(s_playerMdls.front().scn))
    {
        // Only small models so far: the body's active palette slot (may be a frame old).
        const PlayerMdl& body = s_playerMdls.front();
        const uint32_t slot = Read8(body.scn + 0x101) ? body.view1 : body.view0;
        M34 v{};
        if (ViewFrom(body, slot, v) && RigidRot(v))
        {
            s_hookView = v;
            s_hookViewOk = true;
        }
    }

    uint32_t saved[8];
    for (int i = 0; i < 8; i++) saved[i] = ctx.r[3 + i];
    // Your own Sonic in your chosen colour too (automatic colour: left as it is).
    const uint32_t ownTint = PuppetTint(Netplay_LocalChosenColor());
    if (ownTint) WriteBp(kBpHostTint, ownTint);
    PPC_ORIGINAL(DrawResMdlDirectly);
    if (ownTint) WriteBp(kBpHostTint, 0);

    // Puppets. A puppet model is drawn right after the same local model in the same pass, so
    // its material / light state is exactly the game's. Models this game is not drawing
    // (last frame) go after the biggest local model of the pass instead.
    // A stale draw (your hidden body during the spin ball) does not count as the game drawing
    // that model: the puppets' copies then go at another anchor, once the camera is known.
    if (calced) s_curDrawnKP.push_back(((uint64_t)m.key << 8) | pass);
    if (!s_puppets.empty() && s_hookViewOk)
        // Any shown player model is an anchor, once the view comes from a player model (a
        // scene model's can be another camera's).
        // Anchors: the body and its companions (eyelids, mouth), shown or not: the game sets up
        // the character's lighting before each of their draws, including your hidden body's
        // while balled.
        DrawPuppets(ctx, base, pass, calced ? m.key : 0,
                    std::find(s_companionKeys.begin(), s_companionKeys.end(), m.key) != s_companionKeys.end());
    for (int i = 0; i < 8; i++) ctx.r[3 + i] = saved[i];
}

// nw4r ScnMdlSimple destructor: runs for every model the game deletes, before it is freed.
PPC_OVERRIDE(ScnMdlSimpleDtor)
{
    if (s_enabled && ctx.r[3]) ForgetModel(ctx.r[3]);
    PPC_ORIGINAL(ScnMdlSimpleDtor);
}
