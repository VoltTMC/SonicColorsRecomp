// A177: display-list structured replay.
#include "gx_dl_replay.h"
#include "gfx_native.h"
#include "gx_shadow.h"
#include "gx_state.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../platform/platform.h"
#include "../render/native_bp.h"

#include <cstdlib>
#include <cstring>
#include <vector>

static uint32_t s_replayActiveAddr = 0;

namespace
{
constexpr uint32_t kCacheSlots = 4096;
constexpr uint32_t kProbe = 16;

enum class Kind : uint8_t
{
    Cp = 1,
    Xf,
    XfIdx,
    BpRun,
    Draw,
};

enum class St : uint8_t
{
    Empty = 0,
    Fingerprint, // saw once; wait for identical re-call before compile
    Ready,
    Volatile, // content changes; never cache
};

struct Rec
{
    Kind kind = Kind::Cp;
    uint8_t op = 0;
    uint8_t cpReg = 0;
    uint8_t vat = 0;
    uint8_t prim = 0;
    uint32_t a = 0;
    uint32_t b = 0;
    uint32_t off = 0;
    uint32_t len = 0;
    // A192: host-endian BP words for BpRun (avoids BE32 on IR hit).
    std::vector<uint32_t> bpWords;
};

struct Entry
{
    uint32_t addr = 0;
    uint32_t size = 0;
    uint64_t hash = 0;
    uint64_t lastUse = 0;
    St state = St::Empty;
    std::vector<Rec> ir;
};

Entry s_cache[kCacheSlots];
uint64_t s_useGen = 1;
DlReplayStats s_stats;
int s_enabled = -1;

inline uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline uint32_t BE32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

uint64_t Fnv1a(const uint8_t* p, size_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint32_t SlotFor(uint32_t addr, uint32_t size)
{
    uint64_t x = ((uint64_t)addr << 32) ^ (uint64_t)size;
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ull;
    x ^= x >> 27;
    return (uint32_t)(x % kCacheSlots);
}

Entry* FindEntry(uint32_t addr, uint32_t size, bool forInsert)
{
    const uint32_t s0 = SlotFor(addr, size);
    Entry* victim = nullptr;
    for (uint32_t i = 0; i < kProbe; i++)
    {
        Entry& e = s_cache[(s0 + i) % kCacheSlots];
        if (e.state != St::Empty && e.addr == addr && e.size == size) return &e;
        if (forInsert)
        {
            if (e.state == St::Empty) return &e;
            if (!victim || e.lastUse < victim->lastUse) victim = &e;
        }
    }
    return forInsert ? victim : nullptr;
}

bool Compile(const uint8_t* p, size_t n, std::vector<Rec>& out)
{
    out.clear();
    out.reserve(n / 8 + 8);
    uint32_t simCp[0x100];
    std::memcpy(simCp, g_gx.cp, sizeof(simCp));
    size_t pos = 0;
    while (pos < n)
    {
        const uint8_t* c = p + pos;
        size_t left = n - pos;
        const uint8_t op = c[0];
        if (op == 0x00)
        {
            size_t k = 1;
            while (k < left && c[k] == 0) k++;
            pos += k;
            continue;
        }
        if (op == 0x08)
        {
            if (left < 6) return false;
            Rec r{};
            r.kind = Kind::Cp;
            r.cpReg = c[1];
            r.a = BE32(c + 2);
            simCp[r.cpReg] = r.a;
            out.push_back(r);
            pos += 6;
            continue;
        }
        if (op == 0x10)
        {
            if (left < 5) return false;
            const uint32_t w = BE32(c + 1);
            const uint32_t count = ((w >> 16) & 0xF) + 1;
            const size_t need = 5 + 4 * (size_t)count;
            if (left < need) return false;
            Rec r{};
            r.kind = Kind::Xf;
            r.a = w & 0xFFFF;
            r.b = count;
            r.off = (uint32_t)(pos + 5);
            r.len = 4 * count;
            out.push_back(r);
            pos += need;
            continue;
        }
        if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38)
        {
            size_t run = 0;
            do
            {
                if (left - run < 5) break;
                const uint8_t rop = c[run];
                if (rop != 0x20 && rop != 0x28 && rop != 0x30 && rop != 0x38) break;
                Rec r{};
                r.kind = Kind::XfIdx;
                r.op = rop;
                r.a = BE32(c + run + 1);
                out.push_back(r);
                run += 5;
            } while (run < left);
            if (run == 0) return false;
            pos += run;
            continue;
        }
        if (op == 0x40)
        {
            if (left < 9) return false;
            pos += 9;
            continue;
        }
        if (op == 0x44 || op == 0x48)
        {
            pos += 1;
            continue;
        }
        if (op == 0x61)
        {
            size_t run = 0;
            do
            {
                if (left - run < 5) break;
                if (c[run] != 0x61) break;
                run += 5;
            } while (run < left);
            if (run == 0) return false;
            Rec r{};
            r.kind = Kind::BpRun;
            r.off = (uint32_t)pos;
            r.len = (uint32_t)run;
            // A192: decode BE words once at compile for IR hit replay.
            r.bpWords.reserve(run / 5);
            for (size_t o = 0; o + 5 <= run; o += 5)
                r.bpWords.push_back(BE32(c + o + 1));
            out.push_back(std::move(r));
            pos += run;
            continue;
        }
        if (op & 0x80)
        {
            if (left < 3) return false;
            const int vat = op & 7;
            const int prim = (op >> 3) & 7;
            const uint32_t count = BE16(c + 1);
            VertexLayout layout;
            GX_ComputeLayoutFromWords(simCp[CP_VCD_LO], simCp[CP_VCD_HI], simCp[CP_VAT_A + vat],
                                      simCp[CP_VAT_B + vat], simCp[CP_VAT_C + vat], layout);
            const size_t need = 3 + (size_t)count * layout.size;
            if (left < need) return false;
            if (count)
            {
                Rec r{};
                r.kind = Kind::Draw;
                r.op = op;
                r.vat = (uint8_t)vat;
                r.prim = (uint8_t)prim;
                r.a = count;
                r.off = (uint32_t)(pos + 3);
                r.len = (uint32_t)(need - 3);
                out.push_back(r);
            }
            pos += need;
            continue;
        }
        return false;
    }
    return true;
}

void Replay(uint32_t dlAddr, const uint8_t* base, const std::vector<Rec>& ir)
{
    s_replayActiveAddr = dlAddr;
    // A184: VAT layouts live in vatCache[] — stable addresses so Render_Draw A140 can
    // pointer-match and skip VertexLayout memcmp; no per-draw layout value copy.
    struct Cached
    {
        uint32_t lo = 0, hi = 0, a = 0, b = 0, c = 0;
        bool valid = false;
        VertexLayout l{};
    };
    Cached vatCache[8];

    for (const Rec& r : ir)
    {
        switch (r.kind)
        {
        case Kind::Cp:
            GX_FifoApplyCp(r.cpReg, r.a);
            break;
        case Kind::Xf:
            GX_FifoApplyXfImm(r.a, r.b, base + r.off);
            break;
        case Kind::XfIdx:
            GX_FifoApplyIndexedXf(12 + ((r.op >> 3) & 3), r.a);
            break;
        case Kind::BpRun:
        {
            // A192: IR hit — skip Apply when every compiled word is A179-eligible identity.
            const std::vector<uint32_t>& words = r.bpWords;
            bool allIdent = NativeBP::MaskValue() == 0xFFFFFF && GfxNative_BpIdentFastEnabled() &&
                            !words.empty();
            uint64_t identWords = 0;
            if (allIdent)
            {
                for (uint32_t word : words)
                {
                    const uint32_t reg = word >> 24;
                    const uint32_t val = word & 0xFFFFFF;
                    const bool tev = reg >= 0xE0 && reg <= 0xE7;
                    const bool skipOk =
                        !GxShadow_IsSpecial(reg) || (tev && GfxNative_TevIdentSkipEnabled());
                    if (reg >= 0x100 || !skipOk || NativeBP::Reg(reg) != val)
                    {
                        allIdent = false;
                        break;
                    }
                    identWords++;
                }
            }
            if (allIdent && identWords)
            {
                GfxNative_NoteA192DlBpIdentSkip(identWords);
                break;
            }
            // Non-identity: A173 burst on host-endian IR words (no BE32).
            if (!words.empty() && GfxNative_BpBurstApplyEnabled())
                GX_ApplyBpWordBurstHost(words.data(), words.size());
            else if (GfxNative_BpBurstApplyEnabled())
                (void)GX_ApplyBpBurst(base + r.off, r.len);
            else
            {
                for (uint32_t word : words)
                    GX_ApplyBpWord(word);
            }
            break;
        }
        case Kind::Draw:
        {
            Cached& ce = vatCache[r.vat & 7];
            const uint32_t lo = g_gx.cp[CP_VCD_LO], hi = g_gx.cp[CP_VCD_HI];
            const uint32_t va = g_gx.cp[CP_VAT_A + r.vat];
            const uint32_t vb = g_gx.cp[CP_VAT_B + r.vat];
            const uint32_t vc = g_gx.cp[CP_VAT_C + r.vat];
            if (!ce.valid || ce.lo != lo || ce.hi != hi || ce.a != va || ce.b != vb || ce.c != vc)
            {
                GX_ComputeLayout(r.vat, ce.l);
                ce.lo = lo;
                ce.hi = hi;
                ce.a = va;
                ce.b = vb;
                ce.c = vc;
                ce.valid = true;
            }
            if (r.a) Render_Draw(r.prim, r.vat, r.a, base + r.off, ce.l);
            break;
        }
        }
    }
    s_replayActiveAddr = 0;
    Render_ClearA140DlLayoutPtr();
}

} // namespace

uint32_t GxDl_ReplayActiveAddr() { return s_replayActiveAddr; }

bool GxDl_ReplayEnabled()
{
    if (s_enabled < 0)
    {
        const char* e = std::getenv("SCR_A177_DL_REPLAY");
        s_enabled = (e && e[0] == '0') ? 0 : 1;
        if (s_enabled)
            LOG_INFO("A177: DL_REPLAY=1 (default) — hash-keyed display-list IR compile/replay "
                     "(set SCR_A177_DL_REPLAY=0 to disable)");
        else
            LOG_INFO("A177: DL_REPLAY=0 — CallDisplayList always RunCommands");
    }
    return s_enabled != 0;
}

bool GxDl_TryReplay(uint32_t addr, uint32_t size)
{
    if (!GxDl_ReplayEnabled() || !size) return false;
    const uint8_t* p = PhysPtr(addr);
    if (!p) return false;

    const bool prof = GfxNative_ProfEnabled();
    const uint64_t freq = prof ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };

    s_stats.lookups++;

    Entry* e = FindEntry(addr, size, false);
    if (e && e->state == St::Volatile)
    {
        s_stats.misses++;
        return false; // no hash
    }

    const uint64_t tHash = prof ? Platform_PerfCounter() : 0;
    const uint64_t hash = Fnv1a(p, size);
    if (prof) s_stats.hashNs += nsSince(tHash);

    if (e && e->state == St::Ready && e->hash == hash)
    {
        e->lastUse = ++s_useGen;
        s_stats.hits++;
        const uint64_t t0 = prof ? Platform_PerfCounter() : 0;
        Replay(addr, p, e->ir);
        if (prof)
        {
            s_stats.replayNs += nsSince(t0);
            s_stats.replayCmds += e->ir.size();
        }
        return true;
    }

    if (e && e->state == St::Ready && e->hash != hash)
    {
        e->state = St::Volatile;
        e->ir.clear();
        s_stats.misses++;
        return false;
    }

    if (e && e->state == St::Fingerprint)
    {
        if (e->hash != hash)
        {
            e->state = St::Volatile;
            s_stats.misses++;
            return false;
        }
        // Second identical call — compile for subsequent hits.
        std::vector<Rec> ir;
        const uint64_t tC = prof ? Platform_PerfCounter() : 0;
        const bool ok = Compile(p, size, ir);
        if (prof) s_stats.compileNs += nsSince(tC);
        s_stats.misses++;
        if (ok)
        {
            s_stats.compiles++;
            e->ir = std::move(ir);
            e->state = St::Ready;
            e->lastUse = ++s_useGen;
        }
        else
            e->state = St::Volatile;
        return false;
    }

    // First sighting: fingerprint only (no compile).
    Entry* slot = e ? e : FindEntry(addr, size, true);
    s_stats.misses++;
    if (slot)
    {
        slot->addr = addr;
        slot->size = size;
        slot->hash = hash;
        slot->lastUse = ++s_useGen;
        slot->state = St::Fingerprint;
        slot->ir.clear();
    }
    return false;
}

const DlReplayStats& GxDl_Stats() { return s_stats; }
void GxDl_ResetStats() { s_stats = {}; }

void GxDl_LogStats(const char* tag)
{
    const uint64_t ops = s_stats.hits + s_stats.misses;
    LOG_INFO("A177-{}: opt={} lookups={} hits={} misses={} hitPct={:.1f}% compiles={} "
             "replayCmds={} hashMs={:.1f} compileMs={:.1f} replayMs={:.1f}",
             tag ? tag : "stats", GxDl_ReplayEnabled() ? 1 : 0, s_stats.lookups, s_stats.hits,
             s_stats.misses, ops ? (100.0 * (double)s_stats.hits / (double)ops) : 0.0,
             s_stats.compiles, s_stats.replayCmds, s_stats.hashNs / 1e6, s_stats.compileNs / 1e6,
             s_stats.replayNs / 1e6);
}
