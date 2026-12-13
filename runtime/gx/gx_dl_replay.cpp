// A177: display-list structured replay.
#include "gx_dl_replay.h"
#include "gfx_native.h"
#include "gx_shadow.h"
#include "gx_state.h"
#include "vertex_loader.h"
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
    uint8_t trust = 0;
    uint8_t noDraw = 0;
    void* mesh = nullptr;
    std::vector<Rec> ir;
};

void* MeshOf(Entry* e, uint32_t addr, uint32_t size)
{
    if (!e->mesh) e->mesh = Render_DlMesh(addr, size);
    return e->mesh;
}

uint64_t s_stampAcc = 0;
uint32_t s_stampVerts = 0;

struct FirstDraw
{
    bool ok = false;
    VertexLayout l{};
    const uint8_t* data = nullptr;
};

bool MeshOn()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_DL_MESH");
        s = (e && e[0] == '0') ? 0 : 1;
    }
    return s != 0;
}

uint64_t MixStamp(uint64_t h, uint64_t x)
{
    h ^= x;
    h *= 0x100000001B3ull;
    return h;
}

// Indexed attribute bytes can change without the display-list hash changing.
// Direct bytes are already covered by that hash.
void MixIndexed(uint64_t& h, const uint8_t*& s, uint8_t type, uint32_t directBytes, uint32_t baseEa,
                uint32_t stride)
{
    if (!type) return;
    if (type == 1)
    {
        s += directBytes;
        return;
    }
    uint32_t idx;
    if (type == 2)
        idx = *s++;
    else
    {
        idx = (uint32_t)((s[0] << 8) | s[1]);
        s += 2;
    }
    const uint8_t* p = PhysPtr(baseEa + idx * stride);
    uint64_t bits = 0;
    if (p) std::memcpy(&bits, p, sizeof(bits));
    h = MixStamp(h, bits ^ ((uint64_t)baseEa << 32) ^ ((uint64_t)stride << 16) ^ idx);
}

void SamplePos(uint64_t& h, const uint32_t* cp, const VertexLayout& l, const uint8_t* vtx)
{
    static const uint8_t kComp[8] = { 1, 1, 2, 2, 4, 0, 0, 0 };
    const uint8_t* s = vtx;
    if (l.posMtxIdx) s++;
    for (int i = 0; i < 8; i++)
        if (l.texMtxIdx[i]) s++;
    const uint32_t posN = l.posCnt ? 3u : 2u;
    MixIndexed(h, s, l.pos, kComp[l.posFmt] * posN, cp[CP_ARRAY_BASE], cp[CP_ARRAY_STRIDE]);
}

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
    const uint8_t* end = p + n;
    while (p + 8 <= end)
    {
        uint64_t w;
        memcpy(&w, p, 8);
        h ^= w;
        h *= 0x100000001B3ull;
        p += 8;
    }
    while (p < end)
    {
        h ^= *p++;
        h *= 0x100000001B3ull;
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

void NoteFirstDraw(const uint8_t* base, const std::vector<Rec>& ir, FirstDraw* first)
{
    if (!first) return;
    *first = {};
    uint32_t cp[0x100];
    std::memcpy(cp, g_gx.cp, sizeof(cp));
    for (const Rec& r : ir)
    {
        if (r.kind == Kind::Cp)
        {
            cp[r.cpReg] = r.a;
            continue;
        }
        if (r.kind != Kind::Draw || !r.a) continue;
        const int vat = r.vat & 7;
        GX_ComputeLayoutFromWords(cp[CP_VCD_LO], cp[CP_VCD_HI], cp[CP_VAT_A + vat], cp[CP_VAT_B + vat],
                                  cp[CP_VAT_C + vat], first->l);
        first->ok = true;
        first->data = base + r.off;
        return;
    }
}

uint64_t StampIR(const uint8_t* base, const std::vector<Rec>& ir, FirstDraw* first)
{
    uint32_t cp[0x100];
    std::memcpy(cp, g_gx.cp, sizeof(cp));
    s_stampAcc = 14695981039346656037ull;
    s_stampVerts = 0;
    if (first) *first = {};
    VertexLayout lay{};
    uint32_t clo = 0, chi = 0, ca = 0, cb = 0, cc = 0;
    int cvat = -1;
    uint32_t drawi = 0;
    for (const Rec& r : ir)
    {
        if (r.kind == Kind::Cp)
        {
            cp[r.cpReg] = r.a;
            continue;
        }
        if (r.kind != Kind::Draw || !r.a) continue;
        const bool sample = (drawi & 3u) == 0;
        drawi++;
        if (first && !first->ok)
        {
            // Layout for the spot-check, even when this draw is not part of the stamp.
        }
        if (!sample && first && first->ok)
        {
            s_stampVerts += r.a;
            continue;
        }
        const int vat = r.vat & 7;
        const uint32_t lo = cp[CP_VCD_LO], hi = cp[CP_VCD_HI];
        const uint32_t va = cp[CP_VAT_A + vat], vb = cp[CP_VAT_B + vat], vc = cp[CP_VAT_C + vat];
        if (cvat != vat || clo != lo || chi != hi || ca != va || cb != vb || cc != vc)
        {
            GX_ComputeLayoutFromWords(lo, hi, va, vb, vc, lay);
            cvat = vat;
            clo = lo;
            chi = hi;
            ca = va;
            cb = vb;
            cc = vc;
        }
        if (first && !first->ok)
        {
            first->ok = true;
            first->l = lay;
            first->data = base + r.off;
        }
        if (sample && lay.size)
            SamplePos(s_stampAcc, cp, lay, base + r.off);
        s_stampVerts += r.a;
    }
    return s_stampAcc;
}

void Replay(uint32_t dlAddr, const uint8_t* base, const std::vector<Rec>& ir, bool useGpu, bool fill, void* mesh)
{
    s_replayActiveAddr = dlAddr;
    uint32_t drawOrd = 0;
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
            if (r.a && useGpu && mesh && Render_DlDraw(mesh, drawOrd, r.prim, 0))
            {
                drawOrd++;
                break;
            }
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
            if (r.a)
            {
                const uint32_t comps = VertexLoader_Components(ce.l);
                const bool drew = useGpu && mesh && Render_DlDraw(mesh, drawOrd, r.prim, comps);
                if (!drew)
                {
                    if (!(fill && mesh &&
                          Render_DlBuildAndSubmit(mesh, ce.l, base + r.off, r.a, r.prim, comps)))
                    {
                        Render_Draw(r.prim, r.vat, r.a, base + r.off, ce.l);
                        if (fill && mesh) Render_DlBuildAdd(mesh, ce.l, base + r.off, r.a, r.prim);
                    }
                }
                drawOrd++;
            }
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

    // A trusted mesh was checked recently. Skip the full display-list hash and the
    // array walk; both were multi-millisecond on a heavy copy.
    if (MeshOn() && e && e->state == St::Ready && e->trust)
    {
        void* mesh = MeshOf(e, addr, size);
        if (Render_DlHasBuffers(mesh) || e->noDraw)
        {
            e->trust--;
            e->lastUse = ++s_useGen;
            s_stats.hits++;
            s_stats.reuse++;
            Replay(addr, p, e->ir, Render_DlHasBuffers(mesh), false, mesh);
            if ((s_stats.hits & 4095u) == 0)
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} hashMB {:.1f}", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.hashBytes / 1e6);
            return true;
        }
    }

    const uint64_t hashFreq = Platform_PerfFrequency();
    const uint64_t tHash = Platform_PerfCounter();
    const uint64_t hash = Fnv1a(p, size);
    if (hashFreq) s_stats.hashNs += (Platform_PerfCounter() - tHash) * 1000000000ull / hashFreq;
    s_stats.hashBytes += size;

    if (e && e->state == St::Ready && e->hash == hash)
    {
        e->lastUse = ++s_useGen;
        s_stats.hits++;
        const uint64_t t0 = Platform_PerfCounter();
        const uint64_t freqAll = Platform_PerfFrequency();
        void* mesh = nullptr;
        bool gpu = false;
        if (MeshOn())
        {
            uint32_t bases[24];
            for (int i = 0; i < 12; i++)
            {
                bases[i] = g_gx.cp[CP_ARRAY_BASE + i];
                bases[12 + i] = g_gx.cp[CP_ARRAY_STRIDE + i];
            }
            uint64_t headBits = 0;
            if (const uint8_t* hp = PhysPtr(bases[0])) std::memcpy(&headBits, hp, sizeof(headBits));
            const uint64_t head = MixStamp(headBits, bases[0] ^ ((uint64_t)bases[12] << 32));
            mesh = MeshOf(e, addr, size);
            const uint64_t tStamp = t0;
            bool quick = mesh && Render_DlHasBuffers(mesh);
            uint64_t stamp = 0;
            FirstDraw first{};
            if (quick)
            {
                // Command bytes already matched. The uploaded mesh stays valid until
                // the display list itself changes; a per-vertex spot check was forcing
                // a rebuild on most heavy calls.
                gpu = true;
                e->trust = 3;
            }
            else
            {
                if (mesh) Render_DlBuildBegin(mesh);
                e->trust = 3;
                s_stats.rebuild++;
            }
            (void)bases;
            (void)head;
            if (gpu) s_stats.reuse++;
            if (freqAll) s_stats.stampNs += (Platform_PerfCounter() - tStamp) * 1000000000ull / freqAll;
            const uint64_t tReplay = Platform_PerfCounter();
            Replay(addr, p, e->ir, gpu, !gpu && !quick, mesh);
            if (freqAll) s_stats.replayNs += (Platform_PerfCounter() - tReplay) * 1000000000ull / freqAll;
            if (!gpu && !quick && mesh)
            {
                Render_DlCommit(mesh, stamp);
                e->noDraw = Render_DlHasBuffers(mesh) ? 0 : 1;
                if (!e->noDraw)
                {
                    NoteFirstDraw(p, e->ir, &first);
                    if (first.ok) Render_DlRemember(mesh, bases, head, first.l, (uint32_t)(first.data - p));
                }
            }
            if ((s_stats.hits & 4095u) == 0)
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} hashMB {:.1f}", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.hashBytes / 1e6);
        }
        else
            Replay(addr, p, e->ir, false, false, nullptr);
        if (prof) s_stats.replayCmds += e->ir.size();
        return true;
    }

    if (e && e->state == St::Ready && e->hash != hash)
    {
        e->state = St::Volatile;
        e->trust = 0;
        e->noDraw = 0;
        e->ir.clear();
        Render_DlDrop(addr, size);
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
        slot->trust = 0;
        slot->noDraw = 0;
        slot->mesh = nullptr;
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
             "replayCmds={} hashMs={:.1f} compileMs={:.1f} replayMs={:.1f} "
             "stabVerts={} stabHit={} stabPct={:.1f}%",
             tag ? tag : "stats", GxDl_ReplayEnabled() ? 1 : 0, s_stats.lookups, s_stats.hits,
             s_stats.misses, ops ? (100.0 * (double)s_stats.hits / (double)ops) : 0.0,
             s_stats.compiles, s_stats.replayCmds, s_stats.hashNs / 1e6, s_stats.compileNs / 1e6,
             s_stats.replayNs / 1e6, s_stats.stabVerts, s_stats.stabHitVerts,
             s_stats.stabVerts ? (100.0 * (double)s_stats.stabHitVerts / (double)s_stats.stabVerts) : 0.0);
}
