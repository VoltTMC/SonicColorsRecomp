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

// A173: consecutive FIFO/DL 0x61 ops cannot insert draws, so one HasPendingDraw
// probe covers the whole run. After a Flush, pending stays false for the rest.
struct BpFlushState
{
    bool known = false;
    bool pending = false;
};

static bool BpIsSpecialReg(uint32_t reg)
{
    switch (reg)
    {
    case 0x45:
    case 0x47:
    case 0x48:
    case 0x52:
    case 0x65:
    case 0x66:
        return true;
    default:
        if (reg >= 0xE0 && reg <= 0xE7) return true;
        return reg > 0xFF;
    }
}

static bool BpIsTevSpecial(uint32_t reg) { return reg >= 0xE0 && reg <= 0xE7; }

static uint32_t Be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void ApplyBpWordCore(uint32_t word, BpFlushState* flushSt)
{
    const bool prof = GfxNative_ProfEnabled();
    const auto t0 = prof ? clock::now() : clock::time_point{};
    uint64_t flushNs = 0;
    uint64_t onBpNs = 0;

    // A179: identical ordinary/TEV word under full mask — skip PrepareWord entirely.
    if (GfxNative_BpIdentFastEnabled() && NativeBP::MaskValue() == 0xFFFFFF)
    {
        const uint32_t regPeek = word >> 24;
        const uint32_t valPeek = word & 0xFFFFFF;
        if (regPeek < 0x100 && s_valid[regPeek] && NativeBP::Reg(regPeek) == valPeek)
        {
            const bool tev = BpIsTevSpecial(regPeek);
            if (!BpIsSpecialReg(regPeek) || (tev && GfxNative_TevIdentSkipEnabled()))
            {
                GfxNative_NoteBpNop();
                if (tev) GfxNative_NoteTevIdentNop();
                GfxNative_NoteA179BpIdentFast();
                EnsureProf();
                if (s_bpProf || prof)
                {
                    std::lock_guard lk(s_mu);
                    s_prof[regPeek].writes++;
                    s_prof[regPeek].nops++;
                    if (prof)
                    {
                        const uint64_t totalNs = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                      clock::now() - t0)
                                                      .count();
                        GfxNative_NoteBpHandler(totalNs, 0, 0);
                        s_prof[regPeek].cpuNs += totalNs;
                    }
                }
                return;
            }
        }
    }

    // A199: port pre-A7v DX11 ApplyBp (e004c8d) — inline mask/peek like g_gx.bp,
    // Flush under prior state, then thin CommitReg (lazy semantics). No PrepareWord.
    const uint32_t reg = word >> 24;
    const uint32_t val = word & 0xFFFFFF;
    const uint32_t mask = NativeBP::MaskValue();
    NativeBP::SetMaskValue(0xFFFFFF);
    if (reg == 0xFE)
    {
        NativeBP::SetMaskValue(val);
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

    const uint32_t old = NativeBP::Reg(reg);
    const uint32_t nv = (old & ~mask) | (val & mask);
    const bool special = BpIsSpecialReg(reg);
    const bool wasValid = s_valid[reg] != 0;

    EnsureProf();
    if (s_bpProf || prof)
    {
        std::lock_guard lk(s_mu);
        s_prof[reg].writes++;
        if (special) s_prof[reg].special++;
        if (nv != old) s_prof[reg].changes++;
    }

    // Identical ordinary write with a valid shadow: pure no-op (A5b bpNop).
    // A134: TEV color/konst (0xE0–0xE7) with nv==old also no-ops.
    const bool a134TevIdent = GfxNative_TevIdentSkipEnabled() && BpIsTevSpecial(reg);
    if (nv == old && wasValid && (!special || a134TevIdent))
    {
        GfxNative_NoteBpNop();
        if (a134TevIdent) GfxNative_NoteTevIdentNop();
        if (s_bpProf)
        {
            std::lock_guard lk(s_mu);
            s_prof[reg].nops++;
        }
        if (prof)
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
    // A122: skip empty Flush when !HasPendingDraw.
    // A173: reuse burst probe — no re-check until a Flush runs (clears pending).
    if (nv != old || special)
    {
        const bool emptySkipOn = GfxNative_BpEmptyFlushSkipEnabled() || GxDefer_Enabled();
        bool pending = false;
        if (flushSt && flushSt->known)
            pending = flushSt->pending;
        else
        {
            pending = Render_HasPendingDraw();
            if (flushSt)
            {
                flushSt->known = true;
                flushSt->pending = pending;
            }
        }
        const bool skipEmpty = !pending && emptySkipOn;
        if (skipEmpty)
        {
            GfxNative_NoteBpEmptyFlush(true);
            if (GxDefer_Enabled()) GxDefer_NoteFlushSkipped();
        }
        else
        {
            GfxNative_NoteBpEmptyFlush(false);
            const auto tf = prof ? clock::now() : clock::time_point{};
            if (pending) Render_NoteFlushSrc(1, reg);
            Render_Flush();
            if (prof)
                flushNs =
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tf).count();
            if (flushSt)
            {
                flushSt->known = true;
                flushSt->pending = false;
            }
        }
    }
    NativeBP::CommitReg(reg, nv);
    // A172: s_valid / reestablish are GX-thread owned on the Apply hot path — no mutex.
    if (!wasValid) s_reestablish++;
    s_valid[reg] = 1;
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

    if (GxDefer_Enabled()) GxDefer_MarkBp(reg);

    bool a137TevHandled = false;
    if (GfxNative_TevOnBpFastEnabled() && BpIsTevSpecial(reg))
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
            NativeBP::ForceReg(reg, old);
            GfxNative_NoteA137TevKonstInline();
        }
        else
            GfxNative_NoteA137TevColorSkip();
        a137TevHandled = true;
    }

    if (!a137TevHandled)
    {
        const bool needOnBp = GxDefer_NeedsImmediateOnBp(reg);
        const bool skipNoopOnBp =
            !needOnBp && (GfxNative_BpOnBpSkipEnabled() || GxDefer_Enabled());
        if (skipNoopOnBp)
        {
            GfxNative_NoteBpOnBpSkip();
            if (GxDefer_Enabled()) GxDefer_NoteOnBpSkipped();
        }
        else
        {
            GfxNative_NoteBpOnBpCall();
            const auto to = prof ? clock::now() : clock::time_point{};
            Render_OnBP(reg, old, nv);
            if (prof)
                onBpNs =
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - to).count();
        }
    }
    if (prof)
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

void GX_ApplyBpWord(uint32_t word)
{
    ApplyBpWordCore(word, nullptr);
}

size_t GX_ApplyBpBurst(const uint8_t* p, size_t left)
{
    if (!p || left < 5 || p[0] != 0x61) return 0;
    BpFlushState st;
    // One probe for the whole consecutive 0x61 run (A173).
    st.pending = Render_HasPendingDraw();
    st.known = true;
    size_t run = 0;
    uint64_t cmds = 0;
    uint64_t flushes = 0;
    const bool wasPending = st.pending;
    do
    {
        if (left - run < 5) break;
        if (p[run] != 0x61) break;
        const bool pendBefore = st.pending;
        ApplyBpWordCore(Be32(p + run + 1), &st);
        if (pendBefore && !st.pending) flushes++;
        run += 5;
        cmds++;
    } while (run < left);
    GfxNative_NoteA173BpBurst(cmds, wasPending ? 1 : 0, flushes);
    return run;
}

void GX_ApplyBpWordBurstHost(const uint32_t* words, size_t count)
{
    if (!words || !count) return;
    BpFlushState st;
    st.pending = Render_HasPendingDraw();
    st.known = true;
    uint64_t flushes = 0;
    const bool wasPending = st.pending;
    for (size_t i = 0; i < count; i++)
    {
        const bool pendBefore = st.pending;
        ApplyBpWordCore(words[i], &st);
        if (pendBefore && !st.pending) flushes++;
    }
    GfxNative_NoteA173BpBurst(count, wasPending ? 1 : 0, flushes);
}
