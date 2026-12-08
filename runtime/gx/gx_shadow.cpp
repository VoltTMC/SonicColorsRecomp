// A5c: BP shadow validity + shared apply path (FIFO and typed direct).
#include "gx_shadow.h"
#include "gfx_native.h"
#include "gx_defer.h"
#include "gx_state.h"
#include "../log.h"
#include "../render/native_bp.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>

void GX_PE_Finish();
void GX_PE_Token(uint16_t token, bool interrupt);

namespace
{
using clock = std::chrono::steady_clock;
std::mutex s_mu;
uint64_t s_gen = 1;
uint8_t s_valid[0x100];
GxBpRegProf s_prof[0x100];
uint64_t s_invalidations = 0;
uint64_t s_reestablish = 0;
int s_bpProf = -1;

void EnsureProf()
{
    if (s_bpProf >= 0) return;
    const char* e = std::getenv("SCR_A5C_BP_PROFILE");
    s_bpProf = (e && e[0] == '1') ? 1 : 0;
}
} // namespace

bool GxShadow_BpProfileEnabled()
{
    EnsureProf();
    return s_bpProf != 0;
}

void GxShadow_Reset()
{
    std::lock_guard lk(s_mu);
    std::memset(s_valid, 0, sizeof(s_valid));
    std::memset(s_prof, 0, sizeof(s_prof));
    s_gen++;
    s_invalidations = 0;
    s_reestablish = 0;
}

void GxShadow_InvalidateAll(const char* why)
{
    std::lock_guard lk(s_mu);
    std::memset(s_valid, 0, sizeof(s_valid));
    s_gen++;
    s_invalidations++;
    GxDefer_InvalidateAll(why);
    if (why && GfxNative_ProfEnabled())
        LOG_INFO("A5c-shadow: invalidate-all gen={} ({})", s_gen, why);
}

void GxShadow_InvalidateReg(uint32_t reg)
{
    if (reg >= 0x100) return;
    std::lock_guard lk(s_mu);
    s_valid[reg] = 0;
    s_gen++;
    s_invalidations++;
}

bool GxShadow_IsValid(uint32_t reg)
{
    if (reg >= 0x100) return false;
    return s_valid[reg] != 0;
}

uint64_t GxShadow_Generation()
{
    return s_gen;
}

GxBpClass GxShadow_Classify(uint32_t reg)
{
    // Classification from SNCP8P LoadBP / Render_OnBP side effects (A5b/A5c).
    // Do not skip identical writes for Special/Trigger/Unknown.
    switch (reg)
    {
    case 0x45: // PE_DONE / finish
    case 0x47: // PE token
    case 0x48: // PE token + interrupt
        return GxBpClass::Trigger;
    case 0x52: // EFB copy trigger
    case 0x65: // TLUT load
    case 0x66: // TX_INVALTAGS — texture-cache invalidate (SNCP8P GXInvalidateTexAll)
        return GxBpClass::Trigger;
    default:
        if (reg >= 0xE0 && reg <= 0xE7)
            return GxBpClass::Special; // TEV color/konst latch semantics
        if (reg > 0xFF)
            return GxBpClass::Unknown;
        return GxBpClass::Ordinary;
    }
}

bool GxShadow_IsSpecial(uint32_t reg)
{
    const GxBpClass c = GxShadow_Classify(reg);
    return c == GxBpClass::Special || c == GxBpClass::Trigger || c == GxBpClass::Unknown;
}

void GxShadow_NoteDirectBp(uint32_t reg)
{
    if (reg >= 0x100) return;
    EnsureProf();
    if (!s_bpProf && !GfxNative_ProfEnabled()) return;
    std::lock_guard lk(s_mu);
    s_prof[reg].direct++;
}

void GxShadow_NoteInvalidation()
{
    std::lock_guard lk(s_mu);
    s_invalidations++;
}

void GxShadow_NoteReestablish()
{
    std::lock_guard lk(s_mu);
    s_reestablish++;
}

const GxBpRegProf* GxShadow_RegProf() { return s_prof; }

void GxShadow_LogProfile(const char* tag)
{
    EnsureProf();
    if (!s_bpProf) return;
    struct Row
    {
        uint32_t reg;
        uint64_t writes;
    };
    Row top[16]{};
    int ntop = 0;
    uint64_t total = 0, nops = 0, special = 0, direct = 0;
    for (uint32_t r = 0; r < 0x100; r++)
    {
        const GxBpRegProf& p = s_prof[r];
        total += p.writes;
        nops += p.nops;
        special += p.special;
        direct += p.direct;
        if (!p.writes) continue;
        int slot = ntop < 16 ? ntop++ : -1;
        if (slot < 0)
        {
            int worst = 0;
            for (int i = 1; i < 16; i++)
                if (top[i].writes < top[worst].writes) worst = i;
            if (p.writes <= top[worst].writes) continue;
            slot = worst;
        }
        top[slot] = { r, p.writes };
    }
    for (int i = 0; i < ntop; i++)
        for (int j = i + 1; j < ntop; j++)
            if (top[j].writes > top[i].writes)
            {
                Row t = top[i];
                top[i] = top[j];
                top[j] = t;
            }
    LOG_INFO("A5c-bpprof-{}: total={} nops={} special={} direct={} inv={} reest={} gen={}",
             tag ? tag : "stats", total, nops, special, direct, s_invalidations, s_reestablish, s_gen);
    for (int i = 0; i < ntop && i < 12; i++)
    {
        const uint32_t r = top[i].reg;
        const GxBpRegProf& p = s_prof[r];
        LOG_INFO("A5c-bpprof-{}: reg={:02x} class={} writes={} changes={} nops={} special={} direct={} cpuMs={:.3f} flushMs={:.3f} onBpMs={:.3f}",
                 tag ? tag : "stats", r, (int)GxShadow_Classify(r), p.writes, p.changes, p.nops, p.special,
                 p.direct, p.cpuNs / 1e6, p.flushNs / 1e6, p.onBpNs / 1e6);
    }
}

void GX_ApplyBpWord(uint32_t word)
{
    const auto t0 = GfxNative_ProfEnabled() ? clock::now() : clock::time_point{};
    uint64_t flushNs = 0;
    uint64_t onBpNs = 0;
    // A97/A98: NativeBP owns regs + semantics. Prepare (no store) → Flush with
    // prior state → Commit. Pre-A98 ApplyWord-before-Flush could seal/discard
    // pending draws under the *new* GEN_MODE (e.g. cull-all) and starve PE finish.
    const NativeBP::ApplyResult ar = NativeBP::PrepareWord(word);
    const uint32_t reg = ar.reg;

    if (ar.isMask)
    {
        if (GxShadow_BpProfileEnabled())
        {
            std::lock_guard lk(s_mu);
            s_prof[0xFE].writes++;
            s_prof[0xFE].changes++;
            s_valid[0xFE] = 1;
        }
        return;
    }
    if (reg >= 0x100) return;

    const uint32_t old = ar.oldValue;
    const uint32_t nv = ar.newValue;
    const bool special = GxShadow_IsSpecial(reg);
    const bool wasValid = s_valid[reg] != 0;

    EnsureProf();
    if (s_bpProf || GfxNative_ProfEnabled())
    {
        std::lock_guard lk(s_mu);
        s_prof[reg].writes++;
        if (special) s_prof[reg].special++;
        if (nv != old) s_prof[reg].changes++;
    }

    // Identical ordinary write with a valid shadow: pure no-op (A5b bpNop).
    // A134: TEV color/konst (0xE0–0xE7, GxBpClass::Special) with nv==old also no-ops —
    // OnBP would only re-latch the same g_tevKonst/color bits. Triggers (EFB/TLUT/PE/TX_INVAL)
    // still fire on identical writes.
    const GxBpClass cls = GxShadow_Classify(reg);
    const bool a134TevIdent = GfxNative_TevIdentSkipEnabled() && cls == GxBpClass::Special;
    if (nv == old && wasValid && (!special || a134TevIdent))
    {
        GfxNative_NoteBpNop();
        if (a134TevIdent)
            GfxNative_NoteTevIdentNop();
        if (s_bpProf)
        {
            std::lock_guard lk(s_mu);
            s_prof[reg].nops++;
        }
        if (GfxNative_ProfEnabled())
        {
            const uint64_t totalNs =
                (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
            GfxNative_NoteBpHandler(totalNs, 0, 0);
            std::lock_guard lk(s_mu);
            s_prof[reg].cpuNs += totalNs;
        }
        return;
    }

    // Flush pending geometry under the *previous* BP/NativeBP state, then commit.
    // A122: skip empty Flush when !HasPendingDraw (same nonempty gate as Flush / A104 XF).
    // A5f also skips empty Flush when deferred; CommitReg + OnBP remain immediate unless A5f.
    if (nv != old || special)
    {
        const bool pending = Render_HasPendingDraw();
        const bool skipEmpty = !pending && (GfxNative_BpEmptyFlushSkipEnabled() || GxDefer_Enabled());
        if (skipEmpty)
        {
            GfxNative_NoteBpEmptyFlush(true);
            if (GxDefer_Enabled())
                GxDefer_NoteFlushSkipped();
        }
        else
        {
            GfxNative_NoteBpEmptyFlush(false);
            const auto tf = GfxNative_ProfEnabled() ? clock::now() : clock::time_point{};
            Render_Flush();
            if (GfxNative_ProfEnabled())
                flushNs =
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tf).count();
        }
    }
    NativeBP::CommitReg(reg, nv);
    // A172: s_valid / reestablish are GX-thread owned on the Apply hot path — no mutex.
    // Reset/Invalidate* still take s_mu for cross-thread admin.
    if (!wasValid) s_reestablish++;
    s_valid[reg] = 1;
    // A140: TX image/mode/tlut BP writes change Flush texture identity.
    if (nv != old && ((reg >= 0x80 && reg <= 0xBB) || (reg >= 0x30 && reg <= 0x3F)))
        Render_A140NoteTexStateChange();

    switch (reg)
    {
    case 0x45:
        NativeBP::NoteSideEffect(reg);
        if (nv & 2) GX_PE_Finish();
        break;
    case 0x47:
        NativeBP::NoteSideEffect(reg);
        GX_PE_Token((uint16_t)nv, false);
        break;
    case 0x48:
        NativeBP::NoteSideEffect(reg);
        GX_PE_Token((uint16_t)nv, true);
        break;
    case 0x66:
        NativeBP::NoteSideEffect(reg);
        Render_InvalidateTextureCache();
        break;
    default:
        break;
    }

    if (GxDefer_Enabled())
        GxDefer_MarkBp(reg);

    // A137: TEV 0xE0–0xE7 — color already in NativeBP after CommitReg; konst latches into
    // g_tevKonst + ForceReg (same as Render_OnBP). Avoid millions of OnBP calls/XFB.
    bool a137TevHandled = false;
    if (GfxNative_TevOnBpFastEnabled() && reg >= 0xE0 && reg <= 0xE7)
    {
        NativeBP::NoteSideEffect(reg);
        const bool isKonst = (nv >> 23) & 1;
        if (isKonst)
        {
            extern int32_t g_tevKonst[4][4];
            const uint32_t idx = (reg - 0xE0) >> 1;
            if ((reg & 1) == 0)
            {
                g_tevKonst[idx][0] = (int32_t)(nv & 0xFF);
                g_tevKonst[idx][3] = (int32_t)((nv >> 12) & 0xFF);
            }
            else
            {
                g_tevKonst[idx][2] = (int32_t)(nv & 0xFF);
                g_tevKonst[idx][1] = (int32_t)((nv >> 12) & 0xFF);
            }
            // Konst packet must not leave the type/payload in the color BP shadow.
            NativeBP::ForceReg(reg, old);
            GfxNative_NoteA137TevKonstInline();
        }
        else
            GfxNative_NoteA137TevColorSkip();
        a137TevHandled = true;
    }

    // A133: skip no-op OnBP (ordinary regs). Immediate work remains EFB/TLUT/konst
    // (konst/color handled above when A137 is on).
    // A5f MarkBp still runs above when deferred; CommitReg/Flush already done.
    if (!a137TevHandled)
    {
        const bool needOnBp = GxDefer_NeedsImmediateOnBp(reg);
        const bool skipNoopOnBp =
            !needOnBp && (GfxNative_BpOnBpSkipEnabled() || GxDefer_Enabled());
        if (skipNoopOnBp)
        {
            GfxNative_NoteBpOnBpSkip();
            if (GxDefer_Enabled())
                GxDefer_NoteOnBpSkipped();
        }
        else
        {
            GfxNative_NoteBpOnBpCall();
            const auto to = GfxNative_ProfEnabled() ? clock::now() : clock::time_point{};
            Render_OnBP(reg, old, nv);
            if (GfxNative_ProfEnabled())
                onBpNs =
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - to).count();
        }
    }
    if (GfxNative_ProfEnabled())
    {
        const uint64_t totalNs =
            (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        GfxNative_NoteBpHandler(totalNs, flushNs, onBpNs);
        std::lock_guard lk(s_mu);
        s_prof[reg].cpuNs += totalNs;
        s_prof[reg].flushNs += flushNs;
        s_prof[reg].onBpNs += onBpNs;
    }
}
