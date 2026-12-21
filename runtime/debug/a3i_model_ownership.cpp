// Approach A3i — live Sonic ScnMdl ownership + world/view calculation provenance.
#include "../net/netplay.h"
#include "a3i_model_ownership.h"
#include "a3j_model_palette.h"
#include "a3k_owner_transform.h"
#include "pose_capture.h"
#include "a1b_pose_capture.h"
#include "../game_addrs.h"
#include "../gx/gfx_diag.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

namespace
{

std::atomic<int> s_own{ -1 };
std::atomic<int> s_world{ -1 };
std::atomic<int> s_view{ -1 };
std::atomic<int> s_pal{ -1 };

std::mutex s_mu;
A3iFrameSnap s_ring[kA3iRingSize]{};
uint32_t s_ringCount = 0;
uint32_t s_ringWrite = 0;
uint64_t s_seq = 0;
uint32_t s_dumps = 0;
uint64_t s_lastDrainXfb = ~0ull;
std::atomic<uint64_t> s_hookHits{ 0 };
std::atomic<uint64_t> s_hookRejected{ 0 };

// Build-frame calc call buffer (guest thread → copied at OnFrame).
std::mutex s_callMu;
A3iCalcCall s_buildCalls[kA3iMaxCalls]{};
uint32_t s_buildCallN = 0;
uint32_t s_buildCallOvf = 0;
uint64_t s_buildXfb = 0;

// Prior primary for stability tracking.
uint32_t s_prevPrimary = 0;
uint8_t s_prevPrimaryStable = 0;

bool EnvFlag(const char* name)
{
    const char* e = std::getenv(name);
    return e && e[0] && e[0] != '0';
}

bool OwnOn()
{
    int v = s_own.load(std::memory_order_relaxed);
    if (v < 0)
    {
        v = EnvFlag("SCR_A3I_MODEL_OWNERSHIP") ? 1 : 0;
        s_own.store(v, std::memory_order_relaxed);
        if (v)
            LOG_INFO("A3i: model ownership enabled (SCR_A3I_MODEL_OWNERSHIP); "
                     "G3dProc this ↔ live shell/body");
    }
    return v != 0;
}

bool WorldOn()
{
    int v = s_world.load(std::memory_order_relaxed);
    if (v < 0)
    {
        v = EnvFlag("SCR_A3I_CALC_WORLD") ? 1 : 0;
        s_world.store(v, std::memory_order_relaxed);
        if (v)
            LOG_INFO("A3i: CalcWorld capture enabled (SCR_A3I_CALC_WORLD)");
    }
    return v != 0;
}

bool ViewOn()
{
    int v = s_view.load(std::memory_order_relaxed);
    if (v < 0)
    {
        v = EnvFlag("SCR_A3I_CALC_VIEW") ? 1 : 0;
        s_view.store(v, std::memory_order_relaxed);
        if (v)
            LOG_INFO("A3i: CalcView/ViewDraw capture enabled (SCR_A3I_CALC_VIEW)");
    }
    return v != 0;
}

bool PalOn()
{
    int v = s_pal.load(std::memory_order_relaxed);
    if (v < 0)
    {
        v = EnvFlag("SCR_A3I_PALETTE_PROVENANCE") ? 1 : 0;
        s_pal.store(v, std::memory_order_relaxed);
        if (v)
            LOG_INFO("A3i: palette provenance enabled (SCR_A3I_PALETTE_PROVENANCE); "
                     "joins A3h indexed-XF → ScnMdl/stage");
    }
    return v != 0;
}

bool AnyOn() { return OwnOn() || WorldOn() || ViewOn() || PalOn(); }

bool GuestOk(uint32_t ea)
{
    if (!ea) return false;
    const uint32_t hi = ea >> 28;
    if (hi != 0x8 && hi != 0x9) return false;
    const uint32_t phys = ea & 0x3FFFFFFFu;
    if (hi == 0x8 && phys < MEM1_SIZE) return true;
    if (hi == 0x9 && phys >= 0x10000000u && phys + 4u <= 0x10000000u + MEM2_SIZE)
        return true;
    return false;
}

uint32_t GuestCanon(uint32_t ea)
{
    if (!ea) return 0;
    // Already canonical MEM1/MEM2 effective.
    if (GuestOk(ea)) return ea;
    return 0;
}

uint32_t HashU32(uint32_t a, uint32_t b)
{
    uint32_t h = 2166136261u;
    h ^= a;
    h *= 16777619u;
    h ^= b;
    h *= 16777619u;
    return h;
}

A3iCalcStage StageFromTask(uint32_t task, uint8_t hook)
{
    if (hook == A3iHook_CalcWorld) return A3iStage_CalcWorld;
    switch (task)
    {
    case kA3iTaskCalcWorld: return A3iStage_CalcWorld;
    case kA3iTaskCalcMat: return A3iStage_CalcMat;
    case kA3iTaskCalcViewCb: return A3iStage_CalcViewCb;
    case kA3iTaskViewDraw: return A3iStage_ViewDraw;
    default: return A3iStage_Other;
    }
}

bool WantTask(uint32_t task, uint8_t hook)
{
    if (hook == A3iHook_CalcWorld) return WorldOn() || OwnOn();
    if (task == kA3iTaskCalcWorld) return WorldOn() || OwnOn();
    if (task == kA3iTaskCalcViewCb || task == kA3iTaskViewDraw)
        return ViewOn() || OwnOn();
    // Ownership mode also samples a few other tasks lightly via OwnOn filter below.
    return OwnOn() && (task == kA3iTaskCalcMat || task == kA3iTaskDrawXlu);
}

// Scan holder [0, maxOff) for a word equal to target; return first hit offset.
bool FindPtrSlot(uint32_t holder, uint32_t target, uint32_t maxOff, uint32_t* outOff)
{
    holder = GuestCanon(holder);
    target = GuestCanon(target);
    if (!holder || !target || !outOff) return false;
    const uint32_t lim = maxOff & ~3u;
    for (uint32_t off = 0; off < lim; off += 4)
    {
        if (!GuestOk(holder + off)) break;
        if (GuestCanon(Read32(holder + off)) == target)
        {
            *outOff = off;
            return true;
        }
    }
    return false;
}

bool LooksLikeScnMdl(uint32_t scn, uint16_t* outNum)
{
    scn = GuestCanon(scn);
    if (!scn || (scn & 3)) return false;
    if (!GuestOk(scn + kA3hScnMdl_NumViewMtx)) return false;
    const uint16_t num = Read16(scn + kA3hScnMdl_NumViewMtx);
    if (num < 4 || num > 256) return false;
    const uint32_t res = GuestCanon(Read32(scn + kA3hScnMdl_ResMdl));
    const uint32_t world = GuestCanon(Read32(scn + kA3hScnMdl_WorldMtxArray));
    const uint32_t view = GuestCanon(Read32(scn + kA3hScnMdl_ViewPosMtxArray));
    if (!res || res < 0x80010000u || (res & 3)) return false;
    if (!world || !view || world == view) return false;
    if ((world & 0xF) || (view & 0xF)) return false;
    if (outNum) *outNum = num;
    return true;
}

void FillScnFields(uint32_t scn, A3iCalcCall& c)
{
    scn = GuestCanon(scn);
    if (!scn || !GuestOk(scn + kA3hScnMdl_NumViewMtx)) return;
    c.resMdlEa = GuestCanon(Read32(scn + kA3hScnMdl_ResMdl));
    c.worldMtxEa = GuestCanon(Read32(scn + kA3hScnMdl_WorldMtxArray));
    c.viewPosEa = GuestCanon(Read32(scn + kA3hScnMdl_ViewPosMtxArray));
    c.numViewMtx = Read16(scn + kA3hScnMdl_NumViewMtx);
}

void ClassifyOwnership(A3iCalcCall& c)
{
    c.ownClass = A3iOwn_Unclassified;
    c.playerAssociated = 0;
    c.pathOffset = 0;
    c.pathHolderKind = 0;
    if (!c.scnMdlEa || !c.bodyEa) return;

    uint32_t off = 0;
    // Body first — strongest evidence (player body is large; scan common component range).
    if (FindPtrSlot(c.bodyEa, c.scnMdlEa, 0x2E00, &off))
    {
        c.ownClass = A3iOwn_PlayerProven;
        c.playerAssociated = 1;
        c.pathOffset = off;
        c.pathHolderKind = 1;
        return;
    }
    // shell+0x28 inner object (component hub).
    if (c.shellEa && GuestOk(c.shellEa + 0x28))
    {
        const uint32_t inner = GuestCanon(Read32(c.shellEa + 0x28));
        if (inner && FindPtrSlot(inner, c.scnMdlEa, 0x200, &off))
        {
            c.ownClass = A3iOwn_PlayerProven;
            c.playerAssociated = 1;
            c.pathOffset = off;
            c.pathHolderKind = 2;
            return;
        }
    }
    // Direct shell (rare).
    if (c.shellEa && FindPtrSlot(c.shellEa, c.scnMdlEa, 0x200, &off))
    {
        c.ownClass = A3iOwn_PlayerProven;
        c.playerAssociated = 1;
        c.pathOffset = off;
        c.pathHolderKind = 3;
        return;
    }
    // One-level indirect: body[slot] → component[sub] == ScnMdl*.
    if (c.bodyEa)
    {
        for (uint32_t off1 = 0; off1 < 0x200; off1 += 4)
        {
            if (!GuestOk(c.bodyEa + off1)) break;
            const uint32_t comp = GuestCanon(Read32(c.bodyEa + off1));
            if (!comp || comp == c.bodyEa || comp == c.shellEa) continue;
            uint32_t off2 = 0;
            if (FindPtrSlot(comp, c.scnMdlEa, 0x180, &off2))
            {
                c.ownClass = A3iOwn_PlayerProven;
                c.playerAssociated = 1;
                c.pathOffset = (off1 << 16) | (off2 & 0xFFFF);
                c.pathHolderKind = 1;  // body→comp→scn
                return;
            }
        }
    }
}

void PushCall(A3iCalcCall& c)
{
    std::lock_guard<std::mutex> lk(s_callMu);
    const uint64_t xfb = Perf_XfbFrameIndex();
    if (xfb != s_buildXfb)
    {
        s_buildXfb = xfb;
        s_buildCallN = 0;
        s_buildCallOvf = 0;
    }
    if (s_buildCallN >= (uint32_t)kA3iMaxCalls)
    {
        s_buildCallOvf++;
        return;
    }
    s_buildCalls[s_buildCallN++] = c;
}

void CaptureCall(uint32_t scnMdlEaRaw, uint32_t task, uint32_t param, uint8_t hook)
{
    if (!AnyOn()) return;
    const uint64_t hits = s_hookHits.fetch_add(1, std::memory_order_relaxed) + 1;
    if (hits <= 8)
    {
        LOG_INFO("A3i hook hit #{} hook={} rawThis={:08x} task={} param={:08x}",
                 hits, (unsigned)hook, scnMdlEaRaw, task, param);
    }
    if (!WantTask(task, hook))
    {
        s_hookRejected.fetch_add(1, std::memory_order_relaxed);
        return;
    }

    uint32_t scnMdlEa = GuestCanon(scnMdlEaRaw);
    if (!scnMdlEa || !LooksLikeScnMdl(scnMdlEa, nullptr))
    {
        s_hookRejected.fetch_add(1, std::memory_order_relaxed);
        if (hits <= 16)
            LOG_INFO("A3i reject not-ScnMdl rawThis={:08x} hook={} task={}",
                     scnMdlEaRaw, (unsigned)hook, task);
        return;
    }

    A3iCalcCall c{};
    c.scnMdlEa = scnMdlEa;
    c.task = task;
    c.param = param;
    c.hook = hook;
    c.stage = (uint8_t)StageFromTask(task, hook);
    FillScnFields(scnMdlEa, c);

    A1bPoseSnap ply{};
    if (A1b_GetCurrent(ply) && ply.playerValid)
    {
        c.shellEa = ply.playerShellEa;
        c.bodyEa = ply.playerBodyEa;
        c.instanceKey = HashU32(c.shellEa, c.bodyEa);
    }

    if (OwnOn() && c.bodyEa)
        ClassifyOwnership(c);

    PushCall(c);
}

A3iModelRec* FindOrAddModel(A3iFrameSnap& snap, uint32_t scn)
{
    for (uint16_t i = 0; i < snap.modelCount; i++)
        if (snap.models[i].scnMdlEa == scn) return &snap.models[i];
    if (snap.modelCount >= kA3iMaxModels)
    {
        snap.modelOverflow++;
        return nullptr;
    }
    A3iModelRec& m = snap.models[snap.modelCount++];
    m = {};
    m.scnMdlEa = scn;
    return &m;
}

void BuildModels(A3iFrameSnap& snap)
{
    for (uint16_t i = 0; i < snap.callCount; i++)
    {
        const A3iCalcCall& c = snap.calls[i];
        A3iModelRec* m = FindOrAddModel(snap, c.scnMdlEa);
        if (!m) continue;
        if (!m->resMdlEa) m->resMdlEa = c.resMdlEa;
        if (!m->worldMtxEa) m->worldMtxEa = c.worldMtxEa;
        if (!m->viewPosEa) m->viewPosEa = c.viewPosEa;
        if (!m->viewNrmEa && GuestOk(c.scnMdlEa + 0xF8))
            m->viewNrmEa = GuestCanon(Read32(c.scnMdlEa + 0xF8));
        if (!m->viewEnvEa && GuestOk(c.scnMdlEa + 0xFC))
            m->viewEnvEa = GuestCanon(Read32(c.scnMdlEa + 0xFC));
        if (!m->numViewMtx) m->numViewMtx = c.numViewMtx;
        m->shellEa = c.shellEa;
        m->bodyEa = c.bodyEa;
        m->instanceKey = c.instanceKey;
        if (c.stage == A3iStage_CalcWorld) m->worldCalls++;
        else if (c.stage == A3iStage_CalcViewCb || c.stage == A3iStage_ViewDraw)
            m->viewCalls++;
        else m->otherCalls++;

        // Prefer proven over weaker classifications.
        if (c.ownClass == A3iOwn_PlayerProven ||
            (c.ownClass != A3iOwn_Unclassified && m->ownClass == A3iOwn_Unclassified))
        {
            m->ownClass = c.ownClass;
            m->playerAssociated = c.playerAssociated;
            m->pathOffset = c.pathOffset;
            m->pathHolderKind = c.pathHolderKind;
        }
        if (c.playerAssociated) m->playerAssociated = 1;
    }
}

void PickPrimary(A3iFrameSnap& snap)
{
    // Prefer PlayerProven with largest numViewMtx; else reachable with most world+view calls.
    int bestScore = -1;
    int bestIdx = -1;
    for (uint16_t i = 0; i < snap.modelCount; i++)
    {
        const A3iModelRec& m = snap.models[i];
        int score = 0;
        if (m.ownClass == A3iOwn_PlayerProven) score += 10000;
        else if (m.ownClass == A3iOwn_PaletteMatch) score += 5000;
        else if (m.playerAssociated) score += 1000;
        score += (int)m.numViewMtx * 10;
        score += (int)m.worldCalls * 3 + (int)m.viewCalls * 2;
        if (score > bestScore)
        {
            bestScore = score;
            bestIdx = (int)i;
        }
    }
    if (bestIdx < 0) return;
    const A3iModelRec& m = snap.models[bestIdx];
    snap.primaryScnMdlEa = m.scnMdlEa;
    snap.primaryWorldEa = m.worldMtxEa;
    snap.primaryViewPosEa = m.viewPosEa;
    snap.primaryNumViewMtx = m.numViewMtx;
    snap.primaryOwnClass = m.ownClass;
    if (m.ownClass == A3iOwn_PlayerProven)
    {
        snap.provenPath.scnMdlEa = m.scnMdlEa;
        snap.provenPath.offset = m.pathOffset;
        snap.provenPath.holderKind = m.pathHolderKind;
        if (m.pathHolderKind == 1) snap.provenPath.holderEa = m.bodyEa;
        else if (m.pathHolderKind == 2 && m.shellEa && GuestOk(m.shellEa + 0x28))
            snap.provenPath.holderEa = GuestCanon(Read32(m.shellEa + 0x28));
        else snap.provenPath.holderEa = m.shellEa;
    }
    if (snap.primaryScnMdlEa == s_prevPrimary)
        s_prevPrimaryStable = (uint8_t)(s_prevPrimaryStable < 255 ? s_prevPrimaryStable + 1 : 255);
    else
    {
        s_prevPrimary = snap.primaryScnMdlEa;
        s_prevPrimaryStable = 1;
    }
    // Stamp stability onto matching model.
    for (uint16_t i = 0; i < snap.modelCount; i++)
        if (snap.models[i].scnMdlEa == snap.primaryScnMdlEa)
            snap.models[i].stableFrames = s_prevPrimaryStable;
}

void JoinPalettes(A3iFrameSnap& snap, const A3hFrameSnap* a3h)
{
    if (!PalOn() || !a3h) return;
    for (uint16_t pi = 0; pi < a3h->paletteCount && snap.palLinkCount < kA3iMaxPalLinks; pi++)
    {
        const A3hPalette& ap = a3h->pals[pi];
        if (!ap.baseEa || ap.loadHits == 0) continue;

        A3iPalLink link{};
        link.paletteBase = ap.baseEa;
        link.loadHits = ap.loadHits;
        link.arrayKind = ap.arrayKind;
        link.scnMdlEa = ap.scnMdlEa; // may be 0 from A3h miss

        // Match against captured models' World / ViewPos arrays (exact or sub-range).
        for (uint16_t mi = 0; mi < snap.modelCount; mi++)
        {
            A3iModelRec& m = snap.models[mi];
            uint8_t kind = 0;
            // Double-buffer: G3dProc writes ViewPos + k*align32(n*0x30); slot1 was
            // previously missed when span == n*0x30 (strict < excluded the twin).
            const uint32_t raw = m.numViewMtx ? (uint32_t)m.numViewMtx * 0x30u : 0x30u * 64u;
            const uint32_t slot = (raw + 31u) & ~31u;
            const uint32_t span = slot * 2u;
            auto inSlots = [&](uint32_t base) -> bool {
                return base &&
                       (base == ap.baseEa ||
                        (ap.baseEa >= base && ap.baseEa < base + span &&
                         ((ap.baseEa - base) % (slot ? slot : 0x30u)) == 0));
            };
            if (inSlots(m.viewPosEa))
                kind = 1;
            else if (inSlots(m.viewNrmEa) || inSlots(m.viewEnvEa))
                kind = 1;  // view-family (Nrm/Env); still stage ViewDraw
            else if (inSlots(m.worldMtxEa))
                kind = 2;
            if (!kind) continue;

            link.scnMdlEa = m.scnMdlEa;
            link.arrayKind = kind;
            link.ownClass = m.ownClass;
            link.stage = (kind == 1) ? (uint8_t)A3iStage_ViewDraw : (uint8_t)A3iStage_CalcWorld;
            link.confidence = (m.ownClass == A3iOwn_PlayerProven) ? 3
                              : (m.playerAssociated ? 2 : 1);
            if (m.ownClass == A3iOwn_Unclassified)
            {
                m.ownClass = A3iOwn_PaletteMatch;
                link.ownClass = A3iOwn_PaletteMatch;
            }
            break;
        }

        // Sample first matching row map for mtxID/xfRow.
        for (uint16_t ri = 0; ri < a3h->rowMapCount; ri++)
        {
            const A3hRowMap& r = a3h->rows[ri];
            if (r.paletteBase != ap.baseEa) continue;
            link.guestEaSample = r.guestEa;
            link.mtxID = r.mtxID;
            link.xfRow = r.xfRow;
            if (r.stage == 1 && !link.arrayKind) link.arrayKind = 1;
            if (r.stage == 2 && !link.arrayKind) link.arrayKind = 2;
            break;
        }

        if (!link.scnMdlEa) snap.palUnresolved++;
        snap.pals[snap.palLinkCount++] = link;
    }

    // Retroactively mark models whose arrays appear as high-hit pals.
    for (uint16_t mi = 0; mi < snap.modelCount; mi++)
    {
        A3iModelRec& m = snap.models[mi];
        if (m.ownClass != A3iOwn_Unclassified) continue;
        for (uint16_t li = 0; li < snap.palLinkCount; li++)
        {
            if (snap.pals[li].scnMdlEa == m.scnMdlEa && snap.pals[li].loadHits >= 16)
            {
                m.ownClass = A3iOwn_PaletteMatch;
                break;
            }
        }
    }
}

void ScoreStatus(A3iFrameSnap& snap)
{
    snap.ownershipStatus = A3iStatus_Fail;
    snap.calcWorldStatus = A3iStatus_Fail;
    snap.calcViewStatus = A3iStatus_Fail;
    snap.paletteStatus = A3iStatus_Fail;
    snap.rootCompStatus = A3iStatus_Unverified; // never claimed resolved in A3i alone

    if (snap.primaryOwnClass == A3iOwn_PlayerProven && snap.primaryScnMdlEa)
        snap.ownershipStatus = A3iStatus_Pass;
    else if (snap.primaryScnMdlEa &&
             (snap.primaryOwnClass == A3iOwn_PaletteMatch || snap.playerOwnedCalls > 0))
        snap.ownershipStatus = A3iStatus_Partial;
    else if (snap.modelCount > 0)
        snap.ownershipStatus = A3iStatus_Partial;

    if (snap.worldCalls > 0)
        snap.calcWorldStatus =
            (snap.primaryScnMdlEa && snap.primaryWorldEa) ? A3iStatus_Pass : A3iStatus_Partial;
    // View: G3dProc task5 not hooked; ViewPos array base + A3h join is the evidence.
    if (snap.primaryViewPosEa)
        snap.calcViewStatus = A3iStatus_Pass;
    else if (snap.viewCalls > 0)
        snap.calcViewStatus = A3iStatus_Partial;

    uint16_t mapped = 0;
    for (uint16_t i = 0; i < snap.palLinkCount; i++)
        if (snap.pals[i].scnMdlEa) mapped++;
    if (snap.palLinkCount == 0)
        snap.paletteStatus = A3iStatus_Unverified;
    else if (mapped > 0 && snap.palUnresolved == 0 &&
             snap.primaryOwnClass == A3iOwn_PlayerProven)
        snap.paletteStatus = A3iStatus_Pass;
    else if (mapped > 0)
        snap.paletteStatus = A3iStatus_Partial;
}

void DumpSnap(const A3iFrameSnap& snap)
{
    // Prefer gameplay frames (live shell) and non-empty calc captures.
    const bool hasShell = snap.playerShellEa != 0;
    const bool interesting = snap.callCount > 0 || hasShell || snap.primaryScnMdlEa != 0;
    if (!interesting && s_dumps >= 4) return;
    // Separate budgets: menu-only vs in-stage with shell.
    static uint32_t s_shellDumps = 0;
    if (hasShell)
    {
        if (s_shellDumps >= 32) return;
        s_shellDumps++;
    }
    else if (s_dumps >= 24) return;
    s_dumps++;
    LOG_INFO("A3i xfb={} sim={} shell={:08x} body={:08x} inst={:08x} "
             "calls={} ovf={} models={} world={} view={} plyCalls={} unclass={} "
             "hookHits={} hookRej={}",
             snap.xfbIndex, snap.simFrameId, snap.playerShellEa, snap.playerBodyEa,
             snap.playerInstanceKey, snap.callCount, snap.callOverflow, snap.modelCount,
             snap.worldCalls, snap.viewCalls, snap.playerOwnedCalls, snap.unclassifiedCalls,
             s_hookHits.load(std::memory_order_relaxed),
             s_hookRejected.load(std::memory_order_relaxed));
    LOG_INFO("A3i primary scn={:08x} world={:08x} viewPos={:08x} nView={} own={} "
             "pathKind={} pathOff={:x} holder={:08x} stable={}",
             snap.primaryScnMdlEa, snap.primaryWorldEa, snap.primaryViewPosEa,
             snap.primaryNumViewMtx, snap.primaryOwnClass,
             snap.provenPath.holderKind, snap.provenPath.offset, snap.provenPath.holderEa,
             s_prevPrimaryStable);
    LOG_INFO("A3i status own={} world={} view={} pal={} root={} palLinks={} unresolved={}",
             snap.ownershipStatus, snap.calcWorldStatus, snap.calcViewStatus,
             snap.paletteStatus, snap.rootCompStatus, snap.palLinkCount, snap.palUnresolved);

    const uint16_t nDump = snap.modelCount < 8 ? snap.modelCount : 8;
    for (uint16_t i = 0; i < nDump; i++)
    {
        const A3iModelRec& m = snap.models[i];
        LOG_INFO("A3i mdl[{}] scn={:08x} res={:08x} W={:08x} Vp={:08x} Vn={:08x} Ve={:08x} "
                 "n={} wC={} vC={} own={} path={}/{:x}",
                 i, m.scnMdlEa, m.resMdlEa, m.worldMtxEa, m.viewPosEa, m.viewNrmEa,
                 m.viewEnvEa, m.numViewMtx, m.worldCalls, m.viewCalls, m.ownClass,
                 m.pathHolderKind, m.pathOffset);
    }
    const uint16_t nPal = snap.palLinkCount < 8 ? snap.palLinkCount : 8;
    for (uint16_t i = 0; i < nPal; i++)
    {
        const A3iPalLink& p = snap.pals[i];
        LOG_INFO("A3i pal[{}] base={:08x} hits={} scn={:08x} kind={} stage={} "
                 "own={} conf={} row={} mtxID={} ea={:08x}",
                 i, p.paletteBase, p.loadHits, p.scnMdlEa, p.arrayKind, p.stage,
                 p.ownClass, p.confidence, p.xfRow, p.mtxID, p.guestEaSample);
    }
}

} // namespace

bool A3i_AnyEnabled() { return AnyOn(); }

bool A3i_NeedsPlayerIdentity() { return AnyOn(); }

void A3i_OnG3dProc(uint32_t scnMdlEa, uint32_t task, uint32_t param, uint8_t hook)
{
    CaptureCall(scnMdlEa, task, param, hook);
}

void A3i_OnCalcWorld(uint32_t scnMdlEa, uint32_t param)
{
    CaptureCall(scnMdlEa, kA3iTaskCalcWorld, param, A3iHook_CalcWorld);
}

void A3i_OnFrame(const A3aFrameSnap& cur, const A3gPoseSnap* pose, const A3hFrameSnap* a3h)
{
    if (!AnyOn()) return;
    if (cur.xfbIndex == s_lastDrainXfb) return;  // already drained this XFB
    s_lastDrainXfb = cur.xfbIndex;

    A3iFrameSnap snap{};
    snap.simFrameId = cur.simFrameId;
    snap.xfbIndex = cur.xfbIndex;
    snap.attempted = 1;

    if (pose && pose->playerShellEa)
    {
        snap.playerShellEa = pose->playerShellEa;
        snap.playerBodyEa = pose->playerBodyEa;
        snap.playerInstanceKey = pose->playerInstanceKey;
    }
    else
    {
        A1bPoseSnap ply{};
        if (A1b_GetCurrent(ply) && ply.playerValid)
        {
            snap.playerShellEa = ply.playerShellEa;
            snap.playerBodyEa = ply.playerBodyEa;
            snap.playerInstanceKey = HashU32(ply.playerShellEa, ply.playerBodyEa);
        }
    }

    {
        std::lock_guard<std::mutex> lk(s_callMu);
        const uint32_t n = s_buildCallN;
        snap.callOverflow = (uint16_t)(s_buildCallOvf > 0xFFFF ? 0xFFFF : s_buildCallOvf);
        snap.callCount = (uint16_t)(n > (uint32_t)kA3iMaxCalls ? kA3iMaxCalls : n);
        for (uint16_t i = 0; i < snap.callCount; i++)
        {
            snap.calls[i] = s_buildCalls[i];
            // Re-classify shell/body if call lacked them.
            if (!snap.calls[i].shellEa && snap.playerShellEa)
            {
                snap.calls[i].shellEa = snap.playerShellEa;
                snap.calls[i].bodyEa = snap.playerBodyEa;
                snap.calls[i].instanceKey = snap.playerInstanceKey;
                if (OwnOn()) ClassifyOwnership(snap.calls[i]);
            }
            const A3iCalcCall& c = snap.calls[i];
            if (c.stage == A3iStage_CalcWorld) snap.worldCalls++;
            else if (c.stage == A3iStage_CalcViewCb || c.stage == A3iStage_ViewDraw)
                snap.viewCalls++;
            if (c.ownClass == A3iOwn_PlayerProven || c.playerAssociated)
                snap.playerOwnedCalls++;
            else snap.unclassifiedCalls++;
        }
        s_buildCallN = 0;
        s_buildCallOvf = 0;
    }

    snap.captured = snap.callCount;
    BuildModels(snap);
    JoinPalettes(snap, a3h);
    PickPrimary(snap);
    ScoreStatus(snap);
    snap.seq = ++s_seq;

    {
        std::lock_guard<std::mutex> lk(s_mu);
        s_ring[s_ringWrite] = snap;
        s_ringWrite = (s_ringWrite + 1) % kA3iRingSize;
        if (s_ringCount < kA3iRingSize) s_ringCount++;
    }

    DumpSnap(snap);
}

void A3i_OnXfbCopyStandalone()
{
    if (!AnyOn()) return;
    // A3a path already drained when SCR_A3A_DRAW_ATTR is on.
    if (std::getenv("SCR_A3A_DRAW_ATTR") && std::getenv("SCR_A3A_DRAW_ATTR")[0] &&
        std::getenv("SCR_A3A_DRAW_ATTR")[0] != '0')
        return;

    A3aFrameSnap cur{};
    cur.xfbIndex = Perf_XfbFrameIndex();
    cur.simFrameId = Perf_GuestFrameIndex();
    A3gPoseSnap pose{};
    const A3gPoseSnap* posePtr = A3g_GetLatest(pose) ? &pose : nullptr;
    A3hFrameSnap a3h{};
    const A3hFrameSnap* a3hPtr = A3h_GetLatest(a3h) ? &a3h : nullptr;
    A3i_OnFrame(cur, posePtr, a3hPtr);
}

bool A3i_GetLatest(A3iFrameSnap& out)
{
    std::lock_guard<std::mutex> lk(s_mu);
    if (!s_ringCount) return false;
    const uint32_t idx = (s_ringWrite + kA3iRingSize - 1) % kA3iRingSize;
    out = s_ring[idx];
    return true;
}

void A3i_OverlayLine(char* buf, size_t bufSize)
{
    if (!buf || !bufSize) return;
    if (!AnyOn())
    {
        std::snprintf(buf, bufSize, "A3i: off");
        return;
    }
    A3iFrameSnap s{};
    if (!A3i_GetLatest(s))
    {
        std::snprintf(buf, bufSize, "A3i: waiting");
        return;
    }
    std::snprintf(buf, bufSize,
                  "A3i scn=%08x own=%u W=%u V=%u pals=%u/%u nV=%u wC=%u vC=%u",
                  s.primaryScnMdlEa, s.primaryOwnClass, s.calcWorldStatus,
                  s.calcViewStatus, s.palLinkCount - s.palUnresolved, s.palLinkCount,
                  s.primaryNumViewMtx, s.worldCalls, s.viewCalls);
}

// --- Guest hooks -------------------------------------------------------------

// Static scenery runs this for every model every frame. The bone matrices only
// change when the parent matrix, the local matrix, the scale, or an animation
// or callback changes. When none of those changed, the previous result is the
// one this function would write again.
//
// That holds only while the output arrays still hold that result. A model that
// is freed and built again at the same address (set objects leave and re-enter
// range, a stage restarts) has the same pointers and inputs but arrays that
// nothing has written yet. Skipping its first run leaves heap garbage in the
// attribute array, and CalcView (fn_805AE340) calls through its billboard
// table with that byte as the index: "indirect call to invalid address"
// (issue #22). So a skip also needs the outputs to be the bytes the last full
// run left: the world matrices (+0xEC), the attribute words (+0xF0), and the
// locked-cache bit CalcWorld sets in +0x104.
struct WorldStill
{
    uint32_t self = 0;
    uint32_t res = 0;
    uint32_t mtx = 0;
    uint32_t code = 0;
    uint32_t flags = 0;
    uint32_t parent = 0;
    uint32_t attrib = 0;
    uint32_t gate = 0;
    uint32_t resSel = 0;
    uint32_t vout = 0;
    uint8_t voutOk = 0;
    uint32_t lcBit = 0;
    uint32_t numMtx = 0;
    uint32_t scale[3]{};
    uint32_t local[12]{};
    uint32_t parentMtx[12]{};
    uint32_t world[12]{};
    std::vector<uint8_t> out;   // numMtx world matrices, then numMtx attribute words
};
static WorldStill s_still[4096];
static std::atomic<uint32_t> s_stillSkip{ 0 };
static std::atomic<uint32_t> s_stillRun{ 0 };
static std::atomic<uint32_t> s_whyCb{ 0 }, s_whyMdl{ 0 }, s_whyChr{ 0 }, s_whyVis{ 0 }, s_whyPat{ 0 };
static std::atomic<uint32_t> s_whyId{ 0 }, s_whyLocal{ 0 }, s_whyScale{ 0 }, s_whyWorld{ 0 }, s_whyParent{ 0 };
static std::atomic<uint32_t> s_whyOut{ 0 };

static bool StillBytes(uint32_t ea, const void* cached, uint32_t n)
{
    const uint8_t* p = g_base + ea;
    if (!HostBytesMapped(p, n)) return false;
    return std::memcmp(p, cached, n) == 0;
}

static bool CopyStillBytes(uint32_t ea, void* dst, uint32_t n)
{
    const uint8_t* p = g_base + ea;
    if (!HostBytesMapped(p, n)) return false;
    std::memcpy(dst, p, n);
    return true;
}

// fn_805B58D0 classifies the scale against this SDA2 float. The bone pass
// uses that class, so a new value has to run the original.
static bool ReadScaleGate(const PPCContext& ctx, uint32_t& out)
{
    const uint32_t ea = ctx.r[2] + 0x1184u;
    if (!HostBytesMapped(g_base + ea, 4)) return false;
    out = Read32(ea);
    return true;
}

// The word that selects the locked-cache bone buffer inside CalcWorld.
static bool ReadResSel(uint32_t res, uint32_t& out)
{
    if (!res || !HostBytesMapped(g_base + res, 0x74)) return false;
    const uint32_t off = Read32(res + 0x70);
    if (off > 0x100000u) return false;
    const uint32_t ea = res + 0x4C + off;
    if (!HostBytesMapped(g_base + ea, 4)) return false;
    out = Read32(ea);
    return true;
}

// CalcWorld writes resSel world matrices and attribute words. CalcView reads
// the count in +0x102 of each array. Check whichever range is larger.
static bool OutputSpan(uint32_t self, uint32_t resSel, uint32_t& n, const uint8_t*& mtx, const uint8_t*& attr)
{
    const uint32_t viewN = Read16(self + 0x102);
    n = resSel > viewN ? resSel : viewN;
    if (n == 0 || n > 1024u) return false;
    const uint32_t m = Read32(self + 0xEC);
    const uint32_t a = Read32(self + 0xF0);
    if (!m || !a) return false;
    mtx = g_base + m;
    attr = g_base + a;
    return HostBytesMapped(mtx, n * 48u) && HostBytesMapped(attr, n * 4u);
}

static bool CalcWorldOutputsStill(uint32_t self, const WorldStill& s)
{
    uint32_t n = 0;
    const uint8_t* mtx = nullptr;
    const uint8_t* attr = nullptr;
    if (!OutputSpan(self, s.resSel, n, mtx, attr)) return false;
    if (n == s.numMtx && s.out.size() == n * 52u && (Read32(self + 0x104) & 1u) == s.lcBit &&
        std::memcmp(mtx, s.out.data(), n * 48u) == 0 && std::memcmp(attr, s.out.data() + n * 48u, n * 4u) == 0)
        return true;
    const uint32_t k = s_whyOut.fetch_add(1, std::memory_order_relaxed) + 1;
    if (k <= 8)
    {
        // The low byte of each attribute word is CalcView's billboard mode;
        // its table at 0x807476D0 has six entries after the unused zero.
        uint32_t bad = 0, mtxDiff = 0, attrDiff = 0;
        const bool sized = n == s.numMtx && s.out.size() == n * 52u;
        for (uint32_t i = 0; i < n; i++)
        {
            if (attr[i * 4u + 3u] > 6u) bad++;
            if (!sized) continue;
            if (std::memcmp(mtx + i * 48u, s.out.data() + i * 48u, 48u)) mtxDiff++;
            if (std::memcmp(attr + i * 4u, s.out.data() + n * 48u + i * 4u, 4u)) attrDiff++;
        }
        LOG_INFO("calcworld: model {:08x} has the inputs of its last run but not its outputs "
                 "({} of {} matrices and {} attribute words changed, {} hold no billboard mode, "
                 "locked-cache bit {}); running the original",
                 self, mtxDiff, n, attrDiff, bad, (Read32(self + 0x104) & 1u) == s.lcBit ? "same" : "changed");
    }
    return false;
}

static bool CalcWorldInputsStill(const PPCContext& ctx)
{
    const uint32_t self = ctx.r[3];
    if (!HostBytesMapped(g_base + self, 0x130)) return false;
    // A callback or an animation can change the bones without touching the
    // local matrix. Those models always run the original. +0x10C is the
    // pointer CalcWorld passes to fn_805AF500, which writes bones.
    if (Read32(self + 0xD4))
    {
        s_whyCb.fetch_add(1, std::memory_order_relaxed);
        s_still[(self >> 4) & 4095u].self = 0;
        return false;
    }
    if (Read32(self + 0x11C))
    {
        s_whyMdl.fetch_add(1, std::memory_order_relaxed);
        s_still[(self >> 4) & 4095u].self = 0;
        return false;
    }
    if (Read32(self + 0x124))
    {
        s_whyChr.fetch_add(1, std::memory_order_relaxed);
        s_still[(self >> 4) & 4095u].self = 0;
        return false;
    }
    if (Read32(self + 0x128))
    {
        s_whyVis.fetch_add(1, std::memory_order_relaxed);
        s_still[(self >> 4) & 4095u].self = 0;
        return false;
    }
    if (Read32(self + 0x10C))
    {
        s_whyPat.fetch_add(1, std::memory_order_relaxed);
        s_still[(self >> 4) & 4095u].self = 0;
        return false;
    }
    uint32_t gate = 0, resSel = 0;
    if (!ReadScaleGate(ctx, gate) || !ReadResSel(Read32(self + 0xE8), resSel)) return false;
    const uint32_t parent = ctx.r[5];
    WorldStill& s = s_still[(self >> 4) & 4095u];
    if (s.self != self || s.res != Read32(self + 0xE8) || s.mtx != Read32(self + 0xEC) ||
        s.code != Read32(self + 0x108) || s.flags != Read32(self + 0xCC) || s.parent != parent ||
        s.attrib != Read32(self + 0xF0) || s.gate != gate || s.resSel != resSel)
    {
        s_whyId.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!StillBytes(self + 0xC, s.local, sizeof(s.local)))
    {
        s_whyLocal.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!StillBytes(self + 0xDC, s.scale, sizeof(s.scale)))
    {
        s_whyScale.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!StillBytes(self + 0x3C, s.world, sizeof(s.world)))
    {
        s_whyWorld.fetch_add(1, std::memory_order_relaxed);
        return false;
    }
    if (!parent) return true;
    if (StillBytes(parent, s.parentMtx, sizeof(s.parentMtx))) return true;
    s_whyParent.fetch_add(1, std::memory_order_relaxed);
    return false;
}

// vtable+0x24 writes the flag word the bone pass ORs in. The skip is valid
// only while that word stays the one recorded after the last full run.
static bool ReadVirtOut(PPCContext& ctx, uint8_t* base, uint32_t self, uint32_t& out)
{
    if (!HostBytesMapped(g_base + self, 4)) return false;
    const uint32_t vt = Read32(self);
    if (!HostBytesMapped(g_base + vt + 0x24, 4)) return false;
    const uint32_t fn = Read32(vt + 0x24);
    if (!fn) return false;
    const uint32_t sp = ctx.r[1];
    const uint32_t lr = ctx.lr;
    const uint32_t r2 = ctx.r[2];
    const uint32_t r3 = ctx.r[3];
    const uint32_t r4 = ctx.r[4];
    const uint32_t r5 = ctx.r[5];
    if (sp < 0x40) return false;
    ctx.r[1] = sp - 0x40;
    if (!HostBytesMapped(g_base + ctx.r[1], 0x40))
    {
        ctx.r[1] = sp;
        return false;
    }
    Write32(ctx.r[1] + 0x18, 0);
    ctx.r[3] = self;
    ctx.r[4] = 0x20001;
    ctx.r[5] = ctx.r[1] + 0x18;
    ctx.lr = 0x805B8928;
    ppc_call_indirect(ctx, base, fn);
    out = Read32(ctx.r[1] + 0x18);
    ctx.r[1] = sp;
    ctx.lr = lr;
    ctx.r[2] = r2;
    ctx.r[3] = r3;
    ctx.r[4] = r4;
    ctx.r[5] = r5;
    return true;
}

static void CalcWorldRemember(uint32_t self, uint32_t parent, uint32_t gate, uint32_t resSel,
                              uint32_t vout, bool voutOk)
{
    if (!HostBytesMapped(g_base + self, 0x130)) return;
    WorldStill& s = s_still[(self >> 4) & 4095u];
    if (Read32(self + 0xD4) | Read32(self + 0x11C) | Read32(self + 0x124) | Read32(self + 0x128) |
        Read32(self + 0x10C))
    {
        s.self = 0;
        return;
    }
    if (parent && !HostBytesMapped(g_base + parent, sizeof(s.parentMtx)))
    {
        s.self = 0;
        return;
    }
    s.self = self;
    s.res = Read32(self + 0xE8);
    s.mtx = Read32(self + 0xEC);
    s.code = Read32(self + 0x108);
    s.flags = Read32(self + 0xCC);
    s.parent = parent;
    s.attrib = Read32(self + 0xF0);
    s.gate = gate;
    s.resSel = resSel;
    s.vout = vout;
    s.voutOk = voutOk ? 1 : 0;
    s.lcBit = Read32(self + 0x104) & 1u;
    uint32_t n = 0;
    const uint8_t* mtx = nullptr;
    const uint8_t* attr = nullptr;
    if (!OutputSpan(self, resSel, n, mtx, attr))
    {
        s.self = 0;
        return;
    }
    s.numMtx = n;
    s.out.resize(n * 52u);
    std::memcpy(s.out.data(), mtx, n * 48u);
    std::memcpy(s.out.data() + n * 48u, attr, n * 4u);
    if (!CopyStillBytes(self + 0xC, s.local, sizeof(s.local)) ||
        !CopyStillBytes(self + 0xDC, s.scale, sizeof(s.scale)) ||
        !CopyStillBytes(self + 0x3C, s.world, sizeof(s.world)) ||
        (parent && !CopyStillBytes(parent, s.parentMtx, sizeof(s.parentMtx))))
        s.self = 0;
}

PPC_OVERRIDE(ScnMdlSimpleCalcWorld)
{
    // This runs for every model. Capture hooks are off unless an env var is
    // set. Static models whose inputs have not changed return here; the bone
    // matrices already stored are what the original would write.
    static int hooks = -1;
    if (hooks < 0)
        hooks = (AnyOn() || A3j_AnyEnabled() || A3k_AnyEnabled() || PoseCapture_Enabled()) ? 1 : 0;
    if (!hooks)
    {
        if (!GfxDiag::Off(GfxDiag::kCalcWorldSkipOff) && CalcWorldInputsStill(ctx))
        {
            uint32_t vout = 0;
            WorldStill& slot = s_still[(ctx.r[3] >> 4) & 4095u];
            if (!(slot.voutOk && ReadVirtOut(ctx, base, ctx.r[3], vout) && vout == slot.vout))
                goto calc_full;
            if (!CalcWorldOutputsStill(ctx.r[3], slot))
                goto calc_full;
            const uint32_t n = ++s_stillSkip;
            if (n == 1024 || n == 4096 || (n & 0x3ffffu) == 0)
                LOG_INFO("calcworld: skipped {} unchanged models ({} still calculated) "
                         "cb {} mdl {} chr {} vis {} pat {} id {} local {} scale {} world {} parent {} out {}",
                         n, s_stillRun.load(), s_whyCb.load(), s_whyMdl.load(), s_whyChr.load(), s_whyVis.load(),
                         s_whyPat.load(), s_whyId.load(), s_whyLocal.load(), s_whyScale.load(), s_whyWorld.load(),
                         s_whyParent.load(), s_whyOut.load());
            return;
        }
    calc_full:
        const uint32_t self = ctx.r[3];
        const uint32_t parent = ctx.r[5];
        uint32_t gate = 0, resSel = 0;
        const bool inputs = ReadScaleGate(ctx, gate) && ReadResSel(Read32(self + 0xE8), resSel);
        PPC_ORIGINAL(ScnMdlSimpleCalcWorld);
        Netplay_OnCalcWorld(self);   // netplay markers: camera from Sonic's model (no-op when off)
        uint32_t vout = 0;
        const bool voutOk = inputs && ReadVirtOut(ctx, base, self, vout);
        if (inputs) CalcWorldRemember(self, parent, gate, resSel, vout, voutOk);
        else s_still[(self >> 4) & 4095u].self = 0;
        ++s_stillRun;
        return;
    }
    const uint32_t th = ctx.r[3];
    const uint32_t param = ctx.r[4];
    if (AnyOn() && (WorldOn() || OwnOn() || ViewOn() || PalOn()))
        A3i_OnCalcWorld(th, param);
    if (A3j_AnyEnabled())
        A3j_OnCalcWorld(th, param);
    if (A3k_AnyEnabled())
        A3k_OnCalcWorld(th, param);
    PPC_ORIGINAL(ScnMdlSimpleCalcWorld);
    Netplay_OnCalcWorld(th);
    if (PoseCapture_Enabled())
        PoseCapture_OnCalcWorld(th);
}
