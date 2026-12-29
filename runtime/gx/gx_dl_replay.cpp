// A177: display-list structured replay.
#include "gx_dl_replay.h"
#include "block_hash.h"
#include "gfx_diag.h"
#include "gfx_native.h"
#include "gx_shadow.h"
#include "gx_state.h"
#include "vertex_loader.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../perf.h"
#include "flush_track.h"
#include "../platform/platform.h"
#include "../render/native_bp.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <format>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

static uint32_t s_replayActiveAddr = 0;

namespace
{
constexpr uint32_t kCacheSlots = 16384;
constexpr int kSpanCap = 32;
// Lists with more than 32 runs still have a stable index pattern. Remembering
// that pattern skips the display-list walk. Past this, the walk stays.
// 8192 left a few large stg110 lists walking every vertex index every frame
// (2-4 lists, 0.1-0.2 ms each, most of the stamp time in light scenes).
constexpr int kTapeCap = 65536;
constexpr uint32_t kProbe = 32;

struct TapeSpan
{
    uint32_t index;
    uint32_t run;
    uint16_t elem;
    uint8_t slot;
    uint8_t packed;
};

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
    Volatile, // compile failed, or the command layout itself keeps changing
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

// Every hit reads the scalars and spanLo/spanHi; the arrays after them are only read when
// a list is stamped again. Keep it in that order: with ~3,000 lists a frame this struct
// was the largest source of cache misses on the GX thread.
struct alignas(64) Entry
{
    uint32_t addr = 0;
    uint32_t size = 0;
    St state = St::Empty;
    void* mesh = nullptr;
    std::vector<Rec> ir;
    uint64_t hash = 0;
    // FlushTrack epoch taken just before `hash` was computed (flush_track.h); 0 = none.
    // While no line of the list is flushed or written at or after it, the bytes still
    // hash to `hash` and the hash can be skipped.
    uint64_t hashEpoch = 0;
    uint64_t drawHash = 0; // vertex bytes the GPU mesh was built from; 0 = none
    uint64_t vertStamp = 0; // indexed attribute bytes the mesh was built from
    uint8_t haveVert = 0;
    // XF_MATINDEX_A/B at the upload. Direct matrix indices live in the list
    // hash. These are the defaults baked into vertices that do not carry one.
    uint32_t bakedMtxA = 0;
    uint32_t bakedMtxB = 0;
    uint8_t haveMtx = 0;
    uint8_t haveIndexKind = 0; // 1 = indexKind valid for vcdLo/vcdHi
    uint8_t indexKind = 0;     // 1 = no indexed attributes, 2 = indexed
    uint32_t vcdLo = 0;
    uint32_t vcdHi = 0;
    uint64_t byteHash = 0;
    uint64_t baseStamp = 0;
    // FlushTrack epoch taken before byteHash was computed (0 = none). Reusing byteHash
    // while the bases stay put is only safe while none of the bytes it covers was
    // flushed or written since: the game can rewrite an array in place.
    uint64_t bytesEpoch = 0;
    uint16_t usedSlot = 0; // bit 15: mask known. bits 0-11: a saved run reads that array
    uint64_t vatRegs = 0;
    uint8_t noCp = 0;
    uint8_t watchCount = 0;
    uint8_t watchOk = 0;
    uint8_t spanDraws = 0;
    uint8_t spanCount = 0;
    uint8_t spanOk = 0; // 1 = inline runs, 2 = tape
    std::vector<TapeSpan> tape;
    std::vector<uint16_t> tapeDraws;
    uint64_t lastUse = 0;
    uint8_t trust = 0;
    uint8_t noDraw = 0;
    uint8_t churn = 0; // consecutive structural mismatches; then give up
    uint8_t unstable = 0; // last call was a payload replay; don't trust the mesh yet
    uint8_t largeOnly = 0; // no draw of kSmallDrawVerts or fewer; head is the array base only
    uint8_t haveCheap = 0;
    uint8_t haveSeen = 0;
    uint8_t noMesh = 0; // upload produced no buffers; do not try every frame
    uint64_t cheapHead = 0; // CurrentArrays stamp the GPU mesh was built from
    uint64_t seenHead = 0;
    // Vertex format the IR's draw lengths were checked under (FormatDeps bits
    // and FormatKey of those registers).
    uint32_t fmtDeps = 0;
    uint64_t fmtKey = 0;
    // The IR of the same bytes under the other vertex format, for a list the game
    // draws under two formats of different sizes. Without it every switch recompiled
    // the list and dropped its mesh. Only used after StructureHolds checks it.
    std::vector<Rec> altIr;
    // Guest address range [spanLo, spanHi) per array slot that the saved spans read,
    // with the list's own CP writes applied. Unchanged while the list bytes and the
    // bases match (the skipBytes condition). Checked against bytesEpoch.
    uint64_t spanLo[12]{};
    uint64_t spanHi[12]{};
    // ---- cold from here ----
    // Indexed runs from the last stamp. The index is into the array slot, so a
    // new base (double buffer) reuses the run and reads the new bytes.
    // Valid while the display-list hash still matches.
    uint32_t spanIndex[kSpanCap]{};
    uint32_t spanRun[kSpanCap]{};
    uint16_t spanElem[kSpanCap]{};
    uint8_t spanSlot[kSpanCap]{};
    uint8_t spanPacked[kSpanCap]{};
    uint8_t spanDrawCount[kSpanCap]{};
    uint64_t watchPages[16]{};
    // Stage profile only (StampDiag): the last few base stamps this list was stamped under.
    uint64_t diagBase[4]{};
    uint8_t diagBaseN = 0;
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
    return s != 0 && !GfxDiag::Off(GfxDiag::kDlMeshOff);
}

uint64_t MixStamp(uint64_t h, uint64_t x)
{
    h ^= x;
    h *= 0x100000001B3ull;
    return h;
}

// Position, normal, and color0 arrays. Display-list bytes do not include them,
// and grass rewrites them every frame. The first 8 bytes plus the base/stride
// are enough to tell a moving buffer from a static one.
void CurrentArrays(uint32_t bases[24], uint64_t& head)
{
    uint64_t h = 0;
    for (int i = 0; i < 12; i++)
    {
        bases[i] = g_gx.cp[CP_ARRAY_BASE + i];
        bases[12 + i] = g_gx.cp[CP_ARRAY_STRIDE + i];
    }
    for (int slot = 0; slot < 3; slot++)
    {
        uint64_t bits = 0;
        const uint32_t base = bases[slot];
        if (base)
        {
            if (const uint8_t* hp = PhysPtr(base))
                std::memcpy(&bits, hp, sizeof(bits));
        }
        h = MixStamp(h, bits ^ ((uint64_t)base << 32) ^ bases[12 + slot] ^ ((uint64_t)slot << 48));
    }
    head = h;
}

// Indexed vertices live outside the display list. The array head is only the
// first 8 bytes at the base, which a map triangle often does not use, so a
// stale black polygon stays until the list is dropped. Hashing every vertex of
// every draw under 96 verts, on every list, every frame, is what pinned
// Aquarium Park at 20–30 Hz. Only quads and tiny UI draws are fully checked.
constexpr uint32_t kSmallDrawVerts = 8;

void MixIndexedBytes(uint64_t& h, const uint32_t* cp, int slot, uint32_t idx, uint32_t nbytes)
{
    const uint32_t base = cp[CP_ARRAY_BASE + slot];
    const uint32_t stride = cp[CP_ARRAY_STRIDE + slot];
    uint8_t buf[16]{};
    const uint32_t n = std::min(16u, nbytes);
    if (n && base)
    {
        if (const uint8_t* p = PhysPtr(base + (uint64_t)idx * stride))
            std::memcpy(buf, p, n);
    }
    uint64_t bits = 0;
    std::memcpy(&bits, buf, 8);
    h = MixStamp(h, bits ^ idx ^ ((uint64_t)slot << 32) ^ n);
    if (n > 8)
    {
        bits = 0;
        std::memcpy(&bits, buf + 8, n - 8);
        h = MixStamp(h, bits);
    }
}

uint64_t HashSmallIndexed(const uint8_t* dl, const std::vector<Rec>& ir)
{
    static const uint8_t kComp[8] = { 1, 1, 2, 2, 4, 0, 0, 0 };
    static const uint8_t kColor[8] = { 2, 3, 4, 2, 3, 4, 0, 0 };
    uint32_t cp[0x100];
    std::memcpy(cp, g_gx.cp, sizeof(cp));
    uint64_t h = 0;
    bool any = false;
    VertexLayout lay{};
    uint32_t clo = 0, chi = 0, ca = 0, cb = 0, cc = 0;
    int cvat = -1;
    for (const Rec& r : ir)
    {
        if (r.kind == Kind::Cp)
        {
            cp[r.cpReg] = r.a;
            continue;
        }
        if (r.kind != Kind::Draw || !r.a || r.a > kSmallDrawVerts) continue;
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
        const uint8_t* s = dl + r.off;
        const uint8_t* end = s + r.len;
        auto eat = [&](uint8_t type, int slot, uint32_t elem, uint32_t nidx, bool keep) {
            if (!type || s > end) return;
            if (type == 1)
            {
                s += elem;
                return;
            }
            for (uint32_t k = 0; k < nidx && s < end; k++)
            {
                uint32_t idx;
                if (type == 2)
                    idx = *s++;
                else
                {
                    if (s + 2 > end) return;
                    idx = (uint32_t)((s[0] << 8) | s[1]);
                    s += 2;
                }
                if (!keep) continue;
                MixIndexedBytes(h, cp, slot, idx, elem);
                any = true;
            }
        };
        for (uint32_t v = 0; v < r.a && s < end; v++)
        {
            if (lay.posMtxIdx && s < end) s++;
            for (int i = 0; i < 8 && s < end; i++)
                if (lay.texMtxIdx[i]) s++;
            const uint32_t posN = lay.posCnt ? 3u : 2u;
            eat(lay.pos, 0, kComp[lay.posFmt] * posN, 1, true);
            if (lay.nrm)
            {
                const uint32_t nidx = (lay.nrmCnt && lay.nrmIndex3) ? 3u : 1u;
                eat(lay.nrm, 1, kComp[lay.nrmFmt] * 3u, nidx, false);
            }
            eat(lay.col[0], 2, kColor[lay.colFmt[0]], 1, true);
            eat(lay.col[1], 3, kColor[lay.colFmt[1]], 1, false);
            for (int i = 0; i < 8; i++)
            {
                const uint32_t tn = lay.texCnt[i] ? 2u : 1u;
                eat(lay.tex[i], 4 + i, kComp[lay.texFmt[i]] * tn, 1, false);
            }
        }
    }
    return any ? h : 1;
}

// The first 8 bytes at an array base miss whenever any mesh sharing that buffer
// rewrites vertex 0. Aquarium Park then decodes every list that points at it.
// Sample the positions this list actually indexes. A static draw stays on the
// GPU; a draw whose own vertices moved still misses and is decoded.
uint64_t SampledHead(const uint8_t* dl, const std::vector<Rec>& ir)
{
    static const uint8_t kComp[8] = { 1, 1, 2, 2, 4, 0, 0, 0 };
    static const uint8_t kColor[8] = { 2, 3, 4, 2, 3, 4, 0, 0 };
    uint32_t cp[0x100];
    std::memcpy(cp, g_gx.cp, sizeof(cp));
    uint64_t h = 0;
    VertexLayout lay{};
    uint32_t clo = 0, chi = 0, ca = 0, cb = 0, cc = 0;
    int cvat = -1;
    auto stream = [](uint8_t type, uint32_t elem, uint32_t nidx) -> uint32_t {
        if (!type) return 0;
        if (type == 1) return elem;
        return (type == 2 ? 1u : 2u) * nidx;
    };
    for (const Rec& r : ir)
    {
        if (r.kind == Kind::Cp)
        {
            cp[r.cpReg] = r.a;
            continue;
        }
        if (r.kind != Kind::Draw || r.a <= kSmallDrawVerts) continue;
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
        uint32_t stride = lay.posMtxIdx ? 1u : 0u;
        for (int i = 0; i < 8; i++)
            if (lay.texMtxIdx[i]) stride++;
        const uint32_t posOff = stride;
        const uint32_t posN = lay.posCnt ? 3u : 2u;
        stride += stream(lay.pos, kComp[lay.posFmt] * posN, 1);
        if (lay.nrm)
        {
            const uint32_t nidx = (lay.nrmCnt && lay.nrmIndex3) ? 3u : 1u;
            stride += stream(lay.nrm, kComp[lay.nrmFmt] * 3u, nidx);
        }
        const uint32_t colOff = stride;
        stride += stream(lay.col[0], kColor[lay.colFmt[0]], 1);
        stride += stream(lay.col[1], kColor[lay.colFmt[1]], 1);
        for (int i = 0; i < 8; i++)
        {
            const uint32_t tn = lay.texCnt[i] ? 2u : 1u;
            stride += stream(lay.tex[i], kComp[lay.texFmt[i]] * tn, 1);
        }
        if (!stride || !r.len) continue;
        const uint8_t* s = dl + r.off;
        const uint8_t* end = s + r.len;
        const uint32_t at[3] = { 0u, r.a / 2u, r.a - 1u };
        for (uint32_t vi : at)
        {
            const uint8_t* vtx = s + (uint64_t)vi * stride;
            if (vtx >= end) continue;
            if (lay.pos >= 2 && vtx + posOff < end)
            {
                uint32_t idx;
                if (lay.pos == 2)
                    idx = vtx[posOff];
                else
                {
                    if (vtx + posOff + 2 > end) continue;
                    idx = (uint32_t)((vtx[posOff] << 8) | vtx[posOff + 1]);
                }
                MixIndexedBytes(h, cp, 0, idx, kComp[lay.posFmt] * posN);
            }
            if (lay.col[0] >= 2 && vtx + colOff < end)
            {
                uint32_t idx;
                if (lay.col[0] == 2)
                    idx = vtx[colOff];
                else
                {
                    if (vtx + colOff + 2 > end) continue;
                    idx = (uint32_t)((vtx[colOff] << 8) | vtx[colOff + 1]);
                }
                MixIndexedBytes(h, cp, 2, idx, kColor[lay.colFmt[0]]);
            }
        }
        h = MixStamp(h, ((uint64_t)cp[CP_ARRAY_BASE] << 32) ^ cp[CP_ARRAY_STRIDE] ^ r.a);
    }
    return h ? h : 1;
}

bool IrHasCp(const std::vector<Rec>& ir)
{
    for (const Rec& r : ir)
        if (r.kind == Kind::Cp) return true;
    return false;
}

uint64_t VatRegsHash()
{
    uint64_t h = 14695981039346656037ull;
    for (int i = 0; i < 8; i++)
    {
        h ^= g_gx.cp[CP_VAT_A + i];
        h *= 0x100000001B3ull;
        h ^= g_gx.cp[CP_VAT_B + i];
        h *= 0x100000001B3ull;
        h ^= g_gx.cp[CP_VAT_C + i];
        h *= 0x100000001B3ull;
    }
    return h;
}

bool IrHasSmallDraw(const std::vector<Rec>& ir)
{
    for (const Rec& r : ir)
        if (r.kind == Kind::Draw && r.a > 0 && r.a <= kSmallDrawVerts)
            return true;
    return false;
}

void MeshArrays(const uint8_t* dl, const std::vector<Rec>& ir, uint32_t bases[24], uint64_t& head)
{
    CurrentArrays(bases, head);
    head = MixStamp(head, HashSmallIndexed(dl, ir));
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
// Address and size of each s_cache slot (size 0 = empty), so a lookup that probes several
// slots stays in one or two cache lines instead of touching a separate Entry per probe.
struct SlotKey
{
    uint32_t addr, size;
};
alignas(64) SlotKey s_cacheKeys[kCacheSlots];
uint64_t s_useGen = 1;

// Heap-backed and sized on first use: as fixed arrays at kTapeCap it would be about
// 0.9 MB of static TLS in every thread, and only the GX thread walks lists.
struct TapeScratch
{
    std::vector<TapeSpan> span;
    std::vector<uint16_t> drawCount;
    int spans = 0;
    int draws = 0;
    uint32_t seen = 0;
    bool overflow = false;
};
thread_local TapeScratch t_tape;
thread_local std::vector<TapeSpan> t_raw;
thread_local std::vector<TapeSpan> t_kept;
// Per-slot guest address range read by the last walk (absolute, see Entry::spanLo).
thread_local uint64_t t_spanLo[12];
thread_local uint64_t t_spanHi[12];

void ResetSpanRanges()
{
    for (int i = 0; i < 12; i++)
    {
        t_spanLo[i] = ~0ull;
        t_spanHi[i] = 0;
    }
}

// Widen t_spanLo/Hi by the guest bytes one span reads (same extent HashSpans hashes).
void NoteSpanRange(const uint32_t* cp, const TapeSpan& k)
{
    if (k.slot >= 12 || !k.run) return;
    const uint64_t stride = cp[CP_ARRAY_STRIDE + k.slot];
    const uint64_t lo = (uint64_t)cp[CP_ARRAY_BASE + k.slot] + (uint64_t)k.index * stride;
    uint64_t len;
    if (k.packed == 2) len = k.run;
    else if (k.packed) len = (uint64_t)k.elem * k.run;
    else len = (uint64_t)(k.run - 1) * stride + k.elem;
    if (!len) return;
    t_spanLo[k.slot] = std::min(t_spanLo[k.slot], lo);
    t_spanHi[k.slot] = std::max(t_spanHi[k.slot], lo + len);
}

static void MixGuest(uint64_t& h, uint32_t ea, uint32_t n);

thread_local bool t_skipHash = false;

static void HashSpans(uint64_t& h, const uint32_t* cp, const TapeSpan* sp, int n)
{
    if (t_skipHash) return;
    for (int i = 0; i < n; i++)
    {
        const uint8_t slot = sp[i].slot;
        if (slot >= 12 || !sp[i].run) continue;
        const uint32_t base = cp[CP_ARRAY_BASE + slot];
        const uint32_t stride = cp[CP_ARRAY_STRIDE + slot];
        if (sp[i].packed == 2)
        {
            MixGuest(h, base + sp[i].index * stride, sp[i].run);
            continue;
        }
        if (!sp[i].elem) continue;
        if (sp[i].packed)
        {
            if (sp[i].elem > 0xFFFFFFFFu / sp[i].run) continue;
            MixGuest(h, base + sp[i].index * stride, (uint32_t)sp[i].elem * sp[i].run);
        }
        else
        {
            for (uint32_t k = 0; k < sp[i].run; k++)
                MixGuest(h, base + (sp[i].index + k) * stride, sp[i].elem);
        }
    }
}

// Many scattered indices into one array become one sequential hash of the
// bytes they touch, including the gaps. A later frame uses the same range, so
// a changed vertex still misses the stamp. Gaps that change force a rebuild.
static void CompactDraw(const std::vector<TapeSpan>& raw, const uint32_t* cp, std::vector<TapeSpan>& out)
{
    out.clear();
    if (raw.empty()) return;
    struct Acc
    {
        uint32_t minI = 0;
        uint32_t maxEnd = 0;
        int n = 0;
        uint16_t elem = 0;
        bool mixed = false;
        bool any = false;
    };
    Acc acc[12]{};
    for (const TapeSpan& s : raw)
    {
        if (s.slot >= 12 || !s.run || s.packed == 2) continue;
        Acc& a = acc[s.slot];
        const uint32_t end = s.index + s.run;
        if (!a.any)
        {
            a.any = true;
            a.elem = s.elem;
            a.minI = s.index;
            a.maxEnd = end;
            a.n = 1;
        }
        else
        {
            if (a.elem != s.elem) a.mixed = true;
            if (s.index < a.minI) a.minI = s.index;
            if (end > a.maxEnd) a.maxEnd = end;
            a.n++;
        }
    }
    bool collapse[12]{};
    TapeSpan range[12]{};
    for (int slot = 0; slot < 12; slot++)
    {
        const Acc& a = acc[slot];
        if (!a.any || a.mixed || a.n < 8 || a.maxEnd <= a.minI) continue;
        const uint32_t stride = cp[CP_ARRAY_STRIDE + slot];
        const uint32_t base = cp[CP_ARRAY_BASE + slot];
        if (!stride || !a.elem) continue;
        const uint32_t count = a.maxEnd - a.minI;
        if (count <= 1 || (a.minI && stride > 0xFFFFFFFFu / a.minI)) continue;
        const uint32_t off = a.minI * stride;
        if (base > 0xFFFFFFFFu - off) continue;
        if (stride > 0xFFFFFFFFu / (count - 1)) continue;
        const uint32_t span = (count - 1) * stride;
        if (span > 0xFFFFFFFFu - a.elem) continue;
        const uint32_t byteLen = span + a.elem;
        if (byteLen > 4u * 1024u * 1024u || off > 0xFFFFFFFFu - byteLen) continue;
        const uint32_t ea = base + off;
        if (!HostBytesMapped(PhysPtr(ea), byteLen)) continue;
        collapse[slot] = true;
        range[slot].index = a.minI;
        range[slot].run = byteLen;
        range[slot].elem = 0;
        range[slot].slot = (uint8_t)slot;
        range[slot].packed = 2;
    }
    for (int slot = 0; slot < 12; slot++)
        if (collapse[slot]) out.push_back(range[slot]);
    for (const TapeSpan& s : raw)
        if (s.slot >= 12 || !collapse[s.slot]) out.push_back(s);
}

void DropSpans(Entry& e)
{
    e.spanOk = 0;
    e.spanCount = 0;
    e.spanDraws = 0;
    e.usedSlot = 0;
    e.bytesEpoch = 0;
    if (e.tape.capacity()) std::vector<TapeSpan>().swap(e.tape);
    if (e.tapeDraws.capacity()) std::vector<uint16_t>().swap(e.tapeDraws);
}
// True when a byte the saved spans read may have changed since bytesEpoch (a flush,
// a device write, or no epoch to compare against). Costs one page read per 4 KiB
// of each slot's range, plus the lines of a page that was touched.
bool SpanBytesTouched(const Entry& e)
{
    if (!e.bytesEpoch || !e.spanOk) return true;
    for (int slot = 0; slot < 12; slot++)
    {
        if (e.spanHi[slot] <= e.spanLo[slot]) continue;
        const uint64_t len = e.spanHi[slot] - e.spanLo[slot];
        if (len > 0xFFFFFFFFull || e.spanLo[slot] > 0xFFFFFFFFull) return true;
        if (FlushTrack_RangeTouchedSince((uint32_t)e.spanLo[slot], (uint32_t)len, e.bytesEpoch)) return true;
    }
    return false;
}

DlReplayStats s_stats;
int s_enabled = -1;

inline uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline uint32_t BE32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// Every indexed attribute byte this list reads. Direct bytes, including per-vertex
// matrix indices, live in the display list, so the list hash covers them. The
// default matrix index is not in either of those and is checked beside this stamp.
// Matrix values stay in xf[] and are applied by the shader, so a new matrix in the
// same slot keeps the mesh. A mesh is drawn only while this stamp still matches
// the upload.
struct StampResult
{
    uint64_t vat = 14695981039346656037ull;
    uint64_t bytes = 14695981039346656037ull;
    bool any = false;
    bool indexed = false;
    uint64_t pages[16]{};
    uint8_t pageN = 0;
    bool overflow = false;
    uint32_t spanIndex[kSpanCap]{};
    uint32_t spanRun[kSpanCap]{};
    uint16_t spanElem[kSpanCap]{};
    uint8_t spanSlot[kSpanCap]{};
    uint8_t spanPacked[kSpanCap]{};
    uint8_t spanDrawCount[kSpanCap]{};
    uint8_t spanDraws = 0;
    uint8_t spanCount = 0;
    bool spanOverflow = false;
};

static void MixGuest(uint64_t& h, uint32_t ea, uint32_t n)
{
    if (!n || ea > 0xFFFFFFFFu) return;
    const uint8_t* p = PhysPtr(ea);
    if (!HostBytesMapped(p, n)) return;
    const uint8_t* end = p + n;
    // A wide window is one sequential read. Eight independent chains keep the
    // multiply from stalling that read. Every byte still enters the hash.
    if (n >= 256)
    {
        uint64_t c0 = h;
        uint64_t c1 = h ^ 0x9e3779b97f4a7c15ull;
        uint64_t c2 = h ^ 0xbf58476d1ce4e5b9ull;
        uint64_t c3 = h ^ 0x94d049bb133111ebull;
        uint64_t c4 = h ^ 0x853a4c3b2f1e0d9cull;
        uint64_t c5 = h ^ 0x6a09e667f3bcc909ull;
        uint64_t c6 = h ^ 0xbb67ae8584caa73bull;
        uint64_t c7 = h ^ 0x3c6ef372fe94f82bull;
        while (p + 64 <= end)
        {
            uint64_t w0, w1, w2, w3, w4, w5, w6, w7;
            std::memcpy(&w0, p, 8);
            std::memcpy(&w1, p + 8, 8);
            std::memcpy(&w2, p + 16, 8);
            std::memcpy(&w3, p + 24, 8);
            std::memcpy(&w4, p + 32, 8);
            std::memcpy(&w5, p + 40, 8);
            std::memcpy(&w6, p + 48, 8);
            std::memcpy(&w7, p + 56, 8);
            c0 = (c0 ^ w0) * 0x100000001B3ull;
            c1 = (c1 ^ w1) * 0x100000001B3ull;
            c2 = (c2 ^ w2) * 0x100000001B3ull;
            c3 = (c3 ^ w3) * 0x100000001B3ull;
            c4 = (c4 ^ w4) * 0x100000001B3ull;
            c5 = (c5 ^ w5) * 0x100000001B3ull;
            c6 = (c6 ^ w6) * 0x100000001B3ull;
            c7 = (c7 ^ w7) * 0x100000001B3ull;
            p += 64;
        }
        const uint64_t chain[8] = { c0, c1, c2, c3, c4, c5, c6, c7 };
        for (uint64_t c : chain)
            h = (h ^ c) * 0x100000001B3ull;
    }
    else if (n >= 16)
    {
        uint64_t h0 = h;
        uint64_t h1 = h ^ 0x9e3779b97f4a7c15ull;
        while (p + 16 <= end)
        {
            uint64_t a, b;
            std::memcpy(&a, p, 8);
            std::memcpy(&b, p + 8, 8);
            h0 = (h0 ^ a) * 0x100000001B3ull;
            h1 = (h1 ^ b) * 0x100000001B3ull;
            p += 16;
        }
        h = h0 ^ (h1 * 0x100000001B3ull);
    }
    while (p + 8 <= end)
    {
        uint64_t w;
        std::memcpy(&w, p, 8);
        h ^= w;
        h *= 0x100000001B3ull;
        p += 8;
    }
    while (p < end)
    {
        h ^= *p++;
        h *= 0x100000001B3ull;
    }
}

uint64_t StampKey(uint64_t vat, uint64_t bytes)
{
    uint64_t h = vat ^ (bytes + 0x9e3779b97f4a7c15ull);
    h *= 0x100000001B3ull;
    return h;
}

StampResult IndexedSourceStamp(const uint8_t* dl, const std::vector<Rec>& ir, bool readMem, bool walkVerts,
                                const uint32_t* replayIndex, const uint32_t* replayRun, const uint16_t* replayElem,
                                const uint8_t* replaySlot, const uint8_t* replayPacked, const uint8_t* replayDrawCount,
                                const TapeSpan* replayTape, const uint16_t* replayDraw16, int replayDraws)
{
    static const uint8_t kComp[8] = { 1, 1, 2, 2, 4, 0, 0, 0 };
    static const uint8_t kColor[8] = { 2, 3, 4, 2, 3, 4, 0, 0 };
    uint32_t cp[0x100];
    std::memcpy(cp, g_gx.cp, sizeof(cp));
    StampResult out;
    VertexLayout lay{};
    uint32_t clo = 0, chi = 0, ca = 0, cb = 0, cc = 0;
    int cvat = -1;
    int drawOrd = 0;
    int replayBegin = 0;   // first span of draw drawOrd (running sum; was re-summed per draw)
    if (walkVerts)
    {
        if (t_tape.span.empty())
        {
            t_tape.span.resize(kTapeCap);
            t_tape.drawCount.resize(kTapeCap);
        }
        t_tape.spans = 0;
        t_tape.draws = 0;
        t_tape.seen = 0;
        t_tape.overflow = false;
        t_raw.clear();
    }
    ResetSpanRanges();
    for (const Rec& r : ir)
    {
        if (r.kind == Kind::Cp)
        {
            cp[r.cpReg] = r.a;
            continue;
        }
        if (r.kind != Kind::Draw || !r.a || !r.len) continue;
        const int vat = r.vat & 7;
        const uint32_t lo = cp[CP_VCD_LO], hi = cp[CP_VCD_HI];
        const uint32_t va = cp[CP_VAT_A + vat], vb = cp[CP_VAT_B + vat], vc = cp[CP_VAT_C + vat];
        // VAT lives outside the list. Without it a new shift reuses the old floats.
        out.vat ^= va;
        out.vat *= 0x100000001B3ull;
        out.vat ^= vb;
        out.vat *= 0x100000001B3ull;
        out.vat ^= vc;
        out.vat *= 0x100000001B3ull;
        out.any = true;
        if (!walkVerts)
        {
            const bool taped = replayTape != nullptr && replayDraw16 != nullptr;
            if (drawOrd < replayDraws && (taped || (replayIndex && replayRun && replayElem && replaySlot &&
                                                    replayPacked && replayDrawCount)))
            {
                const int begin = replayBegin;
                const int nspan = taped ? replayDraw16[drawOrd] : replayDrawCount[drawOrd];
                replayBegin += nspan;
                if (nspan > 0)
                {
                    if (taped)
                    {
                        HashSpans(out.bytes, cp, replayTape + begin, nspan);
                        for (int i = 0; i < nspan; i++) NoteSpanRange(cp, replayTape[begin + i]);
                    }
                    else if (nspan <= kSpanCap)
                    {
                        TapeSpan tmp[kSpanCap];
                        for (int i = 0; i < nspan; i++)
                        {
                            const int s = begin + i;
                            tmp[i].index = replayIndex[s];
                            tmp[i].run = replayRun[s];
                            tmp[i].elem = replayElem[s];
                            tmp[i].slot = replaySlot[s];
                            tmp[i].packed = replayPacked[s];
                        }
                        HashSpans(out.bytes, cp, tmp, nspan);
                        for (int i = 0; i < nspan; i++) NoteSpanRange(cp, tmp[i]);
                    }
                    out.indexed = true;
                }
            }
            if (drawOrd < replayDraws) drawOrd++;
            continue;
        }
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
        const uint8_t* s = dl + r.off;
        const uint8_t* end = s + r.len;
        const uint32_t posN = lay.posCnt ? 3u : 2u;
        const uint32_t posElem = kComp[lay.posFmt] * posN;
        const uint32_t nrmComps = (lay.nrmCnt && !lay.nrmIndex3) ? 9u : 3u;
        const uint32_t nrmElem = kComp[lay.nrmFmt] * nrmComps;
        const uint32_t nidx = (lay.nrmCnt && lay.nrmIndex3) ? 3u : 1u;
        t_raw.clear();
        // Consecutive indices into a packed array are one sequential read.
        // Hashing them one vertex at a time is a random load per index.
        struct Run
        {
            uint32_t idx = 0;
            uint32_t n = 0;
            uint32_t base = 0;
            uint32_t stride = 0;
            uint32_t elem = 0;
            uint8_t slot = 0;
            bool on = false;
        };
        Run run[12]{};
        auto flush = [&](Run& rr) {
            if (!rr.on || !rr.n || !rr.elem) { rr.on = false; return; }
            TapeSpan sp;
            sp.index = rr.idx;
            sp.run = rr.n;
            sp.elem = (uint16_t)rr.elem;
            sp.slot = rr.slot;
            sp.packed = (rr.stride == rr.elem && rr.elem <= 0xFFFFFFFFu / rr.n) ? 1 : 0;
            t_raw.push_back(sp);
            rr.on = false;
        };
        auto push = [&](int slot, uint32_t idx, uint32_t base, uint32_t stride, uint32_t elem) {
            Run& rr = run[slot];
            if (rr.on && rr.base == base && rr.stride == stride && rr.elem == elem && idx == rr.idx + rr.n)
            {
                rr.n++;
                return;
            }
            flush(rr);
            rr.idx = idx;
            rr.n = 1;
            rr.base = base;
            rr.stride = stride;
            rr.elem = elem;
            rr.slot = (uint8_t)slot;
            rr.on = true;
        };
        auto eat = [&](uint8_t type, int slot, uint32_t elem, uint32_t count) {
            if (!type || s > end) return;
            if (type == 1)
            {
                s += (size_t)elem * count;
                return;
            }
            out.indexed = true;
            const uint32_t base = cp[CP_ARRAY_BASE + slot];
            const uint32_t stride = cp[CP_ARRAY_STRIDE + slot];
            for (uint32_t k = 0; k < count && s < end; k++)
            {
                uint32_t idx;
                if (type == 2)
                    idx = *s++;
                else
                {
                    if (s + 2 > end) return;
                    idx = (uint32_t)((s[0] << 8) | s[1]);
                    s += 2;
                }
                push(slot, idx, base, stride, elem);
            }
        };
        for (uint32_t v = 0; v < r.a && s < end; v++)
        {
            if (lay.posMtxIdx && s < end) s++;
            for (int i = 0; i < 8 && s < end; i++)
                if (lay.texMtxIdx[i]) s++;
            eat(lay.pos, 0, posElem, 1);
            if (lay.nrm) eat(lay.nrm, 1, nrmElem, nidx);
            eat(lay.col[0], 2, kColor[lay.colFmt[0]], 1);
            eat(lay.col[1], 3, kColor[lay.colFmt[1]], 1);
            for (int i = 0; i < 8; i++)
            {
                const uint32_t tn = lay.texCnt[i] ? 2u : 1u;
                eat(lay.tex[i], 4 + i, kComp[lay.texFmt[i]] * tn, 1);
            }
        }
        for (Run& rr : run) flush(rr);
        if (t_raw.size() > t_tape.seen) t_tape.seen = (uint32_t)t_raw.size();
        CompactDraw(t_raw, cp, t_kept);
        for (const TapeSpan& k : t_kept) NoteSpanRange(cp, k);
        if (readMem && !t_kept.empty())
            HashSpans(out.bytes, cp, t_kept.data(), (int)t_kept.size());
        if (t_tape.overflow || t_tape.draws >= kTapeCap || t_tape.spans + (int)t_kept.size() > kTapeCap ||
            t_kept.size() > 0xFFFFu)
        {
            t_tape.overflow = true;
            out.spanOverflow = true;
        }
        else
        {
            for (const TapeSpan& s : t_kept)
                t_tape.span[t_tape.spans++] = s;
            const uint16_t n = (uint16_t)t_kept.size();
            t_tape.drawCount[t_tape.draws++] = n;
            if (out.spanDraws < kSpanCap && n <= 255)
            {
                out.spanDrawCount[out.spanDraws] = (uint8_t)n;
                out.spanDraws++;
            }
        }
        t_raw.clear();
    }
    return out;
}

uint64_t DrawPayloadHash(const uint8_t* p, const std::vector<Rec>& ir)
{
    uint64_t h = 14695981039346656037ull;
    for (const Rec& r : ir)
    {
        if (r.kind != Kind::Draw || !r.len) continue;
        const uint8_t* s = p + r.off;
        const uint8_t* end = s + r.len;
        while (s + 8 <= end)
        {
            uint64_t w;
            memcpy(&w, s, 8);
            h ^= w;
            h *= 0x100000001B3ull;
            s += 8;
        }
        while (s < end)
        {
            h ^= *s++;
            h *= 0x100000001B3ull;
        }
    }
    return h ? h : 1;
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
        const uint32_t slot = (s0 + i) % kCacheSlots;
        const SlotKey k = s_cacheKeys[slot];
        if (k.addr == addr && k.size == size) return &s_cache[slot];   // size is never 0 here
        if (!k.size)
        {
            // Slots never become empty again, so nothing past the first empty one can match.
            return forInsert ? &s_cache[slot] : nullptr;
        }
        if (forInsert)
        {
            Entry& e = s_cache[slot];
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
            r.off = (uint32_t)pos;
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
                r.off = (uint32_t)(pos + run);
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

// The current bytes, parsed the way Compile parses them, give the same commands
// at the same offsets with the same lengths. Payloads (CP / XF / BP values and
// vertices) may differ: RefreshIr and the live replay read those. Draw lengths
// come from the vertex format in g_gx.cp and the list's own CP writes.
//
// Checking only that each compiled command was still in place missed a command
// written into what had been NOP padding, a BP run that grew, and a draw whose
// vertex size changed. The list's hash then named those bytes, so every later
// call replayed a program that skipped or added commands RunCommands would not.
bool StructureHolds(const uint8_t* p, uint32_t n, const std::vector<Rec>& ir)
{
    if (ir.empty()) return false;
    uint32_t cp[0x100];
    std::memcpy(cp, g_gx.cp, sizeof(cp));
    size_t k = 0;
    auto take = [&](Kind kind, size_t off) -> const Rec* {
        if (k >= ir.size() || ir[k].kind != kind || ir[k].off != off) return nullptr;
        return &ir[k++];
    };
    VertexLayout lay{};
    uint32_t clo = 0, chi = 0, ca = 0, cb = 0, cc = 0;
    int cvat = -1;
    size_t pos = 0;
    while (pos < n)
    {
        const uint8_t* c = p + pos;
        const size_t left = n - pos;
        const uint8_t op = c[0];
        if (op == 0x00)
        {
            size_t z = 1;
            while (z < left && c[z] == 0) z++;
            pos += z;
            continue;
        }
        if (op == 0x08)
        {
            if (left < 6) return false;
            const Rec* r = take(Kind::Cp, pos);
            if (!r || r->cpReg != c[1]) return false;
            cp[c[1]] = BE32(c + 2);
            pos += 6;
            continue;
        }
        if (op == 0x10)
        {
            if (left < 5) return false;
            const uint32_t count = ((BE32(c + 1) >> 16) & 0xF) + 1;
            const size_t need = 5 + 4 * (size_t)count;
            if (left < need) return false;
            const Rec* r = take(Kind::Xf, pos + 5);
            if (!r || r->b != count) return false;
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
                const Rec* r = take(Kind::XfIdx, pos + run);
                if (!r || r->op != rop) return false;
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
            const Rec* r = take(Kind::BpRun, pos);
            if (!r || r->len != run) return false;
            pos += run;
            continue;
        }
        if (op & 0x80)
        {
            if (left < 3) return false;
            const int vat = op & 7;
            const uint32_t count = BE16(c + 1);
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
            const size_t need = 3 + (size_t)count * lay.size;
            if (left < need) return false;
            if (count)
            {
                const Rec* r = take(Kind::Draw, pos + 3);
                if (!r || r->op != op || r->a != count || r->len != need - 3) return false;
            }
            pos += need;
            continue;
        }
        return false;
    }
    return k == ir.size();
}

// Format registers a draw sizes its vertices with. Bit 0 VCD low, bit 1 VCD
// high, then VAT A/B/C of VAT n at bits 2 + 3n, 3 + 3n and 4 + 3n.
int FormatBit(uint8_t reg)
{
    if (reg == CP_VCD_LO) return 0;
    if (reg == CP_VCD_HI) return 1;
    if (reg >= CP_VAT_A && reg < CP_VAT_A + 8) return 2 + 3 * (reg - CP_VAT_A);
    if (reg >= CP_VAT_B && reg < CP_VAT_B + 8) return 3 + 3 * (reg - CP_VAT_B);
    if (reg >= CP_VAT_C && reg < CP_VAT_C + 8) return 4 + 3 * (reg - CP_VAT_C);
    return -1;
}

// The format registers the list's draws read from outside the list: those the
// list does not write itself before the draw.
uint32_t FormatDeps(const std::vector<Rec>& ir)
{
    uint32_t written = 0, deps = 0;
    for (const Rec& r : ir)
    {
        if (r.kind == Kind::Cp)
        {
            const int bit = FormatBit(r.cpReg);
            if (bit >= 0) written |= 1u << bit;
            continue;
        }
        if (r.kind != Kind::Draw) continue;
        deps |= (3u | (7u << (2 + 3 * (r.vat & 7)))) & ~written;
    }
    return deps;
}

uint64_t FormatKey(uint32_t deps)
{
    uint64_t h = 14695981039346656037ull;
    if (deps & 1u) h = MixStamp(h, g_gx.cp[CP_VCD_LO]);
    if (deps & 2u) h = MixStamp(h, g_gx.cp[CP_VCD_HI]);
    for (int v = 0; v < 8; v++)
    {
        const uint32_t b = deps >> (2 + 3 * v);
        if (b & 1u) h = MixStamp(h, g_gx.cp[CP_VAT_A + v]);
        if (b & 2u) h = MixStamp(h, g_gx.cp[CP_VAT_B + v]);
        if (b & 4u) h = MixStamp(h, g_gx.cp[CP_VAT_C + v]);
    }
    return h;
}

// Call with g_gx.cp as it was when the IR was compiled or checked, before the
// replay applies the list's own CP writes.
void NoteFormat(Entry& e)
{
    e.fmtDeps = FormatDeps(e.ir);
    e.fmtKey = FormatKey(e.fmtDeps);
}

bool SameRec(const Rec& a, const Rec& b)
{
    return a.kind == b.kind && a.op == b.op && a.cpReg == b.cpReg && a.vat == b.vat && a.prim == b.prim &&
           a.a == b.a && a.b == b.b && a.off == b.off && a.len == b.len && a.bpWords == b.bpWords;
}

std::string DescribeRec(const Rec* r)
{
    if (!r) return "none";
    static const char* kNames[] = { "?", "cp", "xf", "xf-idx", "bp", "draw" };
    const int k = (int)r->kind < 6 ? (int)r->kind : 0;
    std::string s = std::format("{} at +{} len {} a {:08x}", kNames[k], r->off, r->len, r->a);
    if (r->kind == Kind::Cp) s += std::format(" reg {:02x}", r->cpReg);
    if (r->kind == Kind::BpRun && !r->bpWords.empty()) s += std::format(" first {:08x}", r->bpWords[0]);
    return s;
}

// SCR_DL_FLUSH_CHECK=1: check only, no behaviour change. Every hashed display list is
// compared with its previous hash at the same address and size, and with whether any of
// its 32-byte lines was flushed by the CPU (dcbf/dcbst) or written by a device since
// then (flush_track.h). A list that changed with neither is a "miss": skipping the hash
// of unflushed lists would have drawn stale data there. "skippable" counts hashes that
// found no change and no flush, which such a skip would save.
namespace
{
struct FlushCheckRec
{
    uint64_t hash = 0;
    uint64_t epoch = 0;
};
struct FlushCheckMiss
{
    uint32_t addr = 0, size = 0;
    uint64_t n = 0;
};
std::unordered_map<uint64_t, FlushCheckRec> s_flushCheck;
uint64_t s_fcChecked = 0, s_fcFirst = 0, s_fcSkippable = 0, s_fcFlushedSame = 0, s_fcFlushedChanged = 0,
         s_fcMiss = 0, s_fcSkipBytes = 0;
FlushCheckMiss s_fcMisses[16];
}

bool FlushCheckOn()
{
    static int on = -1;
    if (on < 0)
    {
        const char* env = std::getenv("SCR_DL_FLUSH_CHECK");
        on = (env && env[0] == '1') ? 1 : 0;
        if (on) LOG_INFO("dl-flush-check: on (SCR_DL_FLUSH_CHECK=1), comparing display-list changes with cache flushes");
    }
    return on != 0;
}

void FlushCheckNote(uint32_t addr, uint32_t size, uint64_t hash, uint64_t epochNow)
{
    FlushCheckRec& r = s_flushCheck[((uint64_t)addr << 32) | size];
    s_fcChecked++;
    if (!r.epoch)
        s_fcFirst++;
    else
    {
        const bool touched = FlushTrack_RangeTouchedSince(addr, size, r.epoch);
        const bool changed = r.hash != hash;
        if (touched && changed) s_fcFlushedChanged++;
        else if (touched) s_fcFlushedSame++;
        else if (!changed)
        {
            s_fcSkippable++;
            s_fcSkipBytes += size;
        }
        else
        {
            s_fcMiss++;
            int slot = -1;
            for (int i = 0; i < 16; i++)
                if (s_fcMisses[i].n && s_fcMisses[i].addr == addr && s_fcMisses[i].size == size)
                {
                    slot = i;
                    break;
                }
            if (slot < 0)
                for (int i = 0; i < 16; i++)
                    if (!s_fcMisses[i].n)
                    {
                        slot = i;
                        s_fcMisses[i].addr = addr;
                        s_fcMisses[i].size = size;
                        LOG_WARN("dl-flush-check: list {:08x} size {:x} changed with no flush or device write", addr,
                                 size);
                        break;
                    }
            if (slot >= 0) s_fcMisses[slot].n++;
        }
    }
    r.hash = hash;
    r.epoch = epochNow;
    if ((s_fcChecked & 0x3FFFFu) == 0)
    {
        std::string top;
        for (const FlushCheckMiss& m : s_fcMisses)
            if (m.n) top += std::format(" {:08x}/{:x}x{}", m.addr, m.size, m.n);
        const double c = (double)s_fcChecked;
        LOG_INFO("dl-flush-check: {} hashes | skippable {:.1f}% ({:.1f} MB) | flushed+changed {:.1f}% | "
                 "flushed+same {:.1f}% | first {:.1f}% | MISS {} ({:.3f}%){}",
                 s_fcChecked, 100.0 * s_fcSkippable / c, s_fcSkipBytes / 1e6, 100.0 * s_fcFlushedChanged / c,
                 100.0 * s_fcFlushedSame / c, 100.0 * s_fcFirst / c, s_fcMiss, 100.0 * s_fcMiss / c, top);
    }
}

// SCR_DL_HASH_SKIP (default on; =0 turns it off): a Ready list none of whose 32-byte
// lines the CPU flushed or a device wrote since its last hash keeps that hash instead
// of hashing ~1 KB again. On a Wii the GPU reads the list from RAM, so the game has to
// flush CPU writes to it; SCR_DL_FLUSH_CHECK over 168 k frames found no list changed
// without a flush or device write. The check mode turns the skip off (it needs hashes).
// Stage profile (SCR_GX_STAGE_PROFILE): why the vertex-source stamp of a mesh-path call
// ran, how long each kind took, and for the full stamps whether the bytes came out the
// same as last time and whether the array bases were ones this list used recently.
// GX thread only; perf.cpp takes and logs them with the gx-stage lines.
enum StampWhy : int
{
    kStampFast = 0,    // bases, VAT and CP unchanged: no bytes read
    kStampSkipBytes,   // bases unchanged, VAT or CP may differ: spans walked, bytes not hashed
    kStampBaseMoved,   // spans known, array bases differ from the last stamp
    kStampNoVert,      // spans known, no mesh built yet (or dropped)
    kStampWalk,        // no saved spans: full IR walk
    kStampWhyCount
};
uint64_t s_stampN[kStampWhyCount], s_stampTicks[kStampWhyCount];
uint64_t s_stampFull = 0, s_stampBytesSame = 0, s_stampBaseSeen = 0, s_stampSameAndSeen = 0;

bool HashSkipOn()
{
    static int on = -1;
    if (on < 0)
    {
        const char* env = std::getenv("SCR_DL_HASH_SKIP");
        on = (env && env[0] == '0') ? 0 : 1;
        if (!on) LOG_INFO("dl-hash-skip: off (SCR_DL_HASH_SKIP=0), every display list is hashed on every call");
    }
    return on != 0;
}

// SCR_DL_VERIFY=1: compile the list's current bytes before every cached replay
// and log the first record the cached program does not match. A program that
// matches is what RunCommands would run for these bytes and this format.
thread_local std::vector<Rec> t_verify;
void VerifyIr(uint32_t addr, uint32_t size, const uint8_t* p, const std::vector<Rec>& ir, const char* path)
{
    static int on = -1;
    if (on < 0)
    {
        const char* env = std::getenv("SCR_DL_VERIFY");
        on = (env && env[0] == '1') ? 1 : 0;
        if (on) LOG_INFO("dl-verify: on (SCR_DL_VERIFY=1), checking each cached display-list replay");
    }
    if (!on) return;
    static uint32_t logs = 0;
    static uint64_t checked = 0, bad = 0;
    checked++;
    if ((checked & 0xFFFFFu) == 0)
        LOG_INFO("dl-verify: {} replays checked, {} did not match their list", checked, bad);
    if (!Compile(p, size, t_verify))
    {
        bad++;
        if (logs++ < 64)
            LOG_WARN("dl-verify: {:08x}/{} {}: the list no longer parses, the cached program has {} records",
                     addr, size, path, ir.size());
        return;
    }
    const size_t n = std::max(ir.size(), t_verify.size());
    for (size_t i = 0; i < n; i++)
    {
        const Rec* a = i < ir.size() ? &ir[i] : nullptr;
        const Rec* b = i < t_verify.size() ? &t_verify[i] : nullptr;
        if (a && b && SameRec(*a, *b)) continue;
        bad++;
        if (logs++ < 64)
            LOG_WARN("dl-verify: {:08x}/{} {}: record {} differs (cached {} records, list {}): cached {}, list {}",
                     addr, size, path, i, ir.size(), t_verify.size(), DescribeRec(a), DescribeRec(b));
        return;
    }
}

// Re-read every compiled payload from the current list bytes. The caller has
// already checked StructureHolds, so each record still sits at the same offset
// with the same opcode and length. An IR hit replays these words instead of the
// list, so they must always match the bytes behind Entry::hash. Refreshing only
// the CP values left stale BP words (TEV colours / konsts) and indexed-XF loads
// in the IR, and objects drew black or tinted with the colours of the old bytes.
void RefreshIr(const uint8_t* p, std::vector<Rec>& ir)
{
    for (Rec& r : ir)
    {
        switch (r.kind)
        {
        case Kind::Cp:
            r.a = BE32(p + r.off + 2);
            break;
        case Kind::Xf:
            r.a = BE32(p + r.off - 4) & 0xFFFF;
            break;
        case Kind::XfIdx:
            r.a = BE32(p + r.off + 1);
            break;
        case Kind::BpRun:
            r.bpWords.resize(r.len / 5);
            for (uint32_t i = 0; i < r.len / 5; i++)
                r.bpWords[i] = BE32(p + r.off + 5 * i + 1);
            break;
        case Kind::Draw:
            break; // vertex bytes are always read live; count is checked by StructureHolds
        }
    }
}

void Replay(uint32_t dlAddr, const uint8_t* base, const std::vector<Rec>& ir, bool useGpu, bool fill, void* mesh,
            bool livePayload = false, bool gpuLarge = false)
{
    GxStageRegion gxStage(kGxStageDlReplay);   // nested draws/BP/XF/Flush are excluded
    s_replayActiveAddr = dlAddr;
    uint32_t drawOrd = 0;
    // Vertex layouts per VAT, keyed by the five CP words GX_ComputeLayout reads. Kept
    // across calls: building (zeroing) eight of them per list was a third of Replay's
    // own time at ~3,000 lists a frame, and a layout is only recomputed when its words change.
    struct Cached
    {
        uint32_t lo = 0, hi = 0, a = 0, b = 0, c = 0;
        bool valid = false;
        VertexLayout l{};
    };
    static thread_local Cached vatCache[8];

    for (const Rec& r : ir)
    {
        switch (r.kind)
        {
        case Kind::Cp:
            if (livePayload)
                GX_FifoApplyCp(base[r.off + 1], BE32(base + r.off + 2));
            else
                GX_FifoApplyCp(r.cpReg, r.a);
            break;
        case Kind::Xf:
        {
            uint32_t addr = r.a;
            if (livePayload)
                addr = BE32(base + r.off - 4) & 0xFFFF;
            GX_FifoApplyXfImm(addr, r.b, base + r.off);
            break;
        }
        case Kind::XfIdx:
            GX_FifoApplyIndexedXf(12 + ((r.op >> 3) & 3),
                                  livePayload ? BE32(base + r.off + 1) : r.a);
            break;
        case Kind::BpRun:
        {
            // Live payload: the compiled BP words are stale. Read the current list.
            if (livePayload)
            {
                (void)GX_ApplyBpBurst(base + r.off, r.len);
                break;
            }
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
            if (r.a && mesh && (useGpu || (gpuLarge && r.a > kSmallDrawVerts)) &&
                Render_DlDraw(mesh, drawOrd, r.prim, 0))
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
                const bool drew = mesh && (useGpu || (gpuLarge && r.a > kSmallDrawVerts)) &&
                                  Render_DlDraw(mesh, drawOrd, r.prim, comps);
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

void GxDl_TakeStampDiag(uint64_t n[5], uint64_t ticks[5], uint64_t& full, uint64_t& bytesSame,
                        uint64_t& baseSeen, uint64_t& sameAndSeen)
{
    for (int i = 0; i < kStampWhyCount; i++)
    {
        n[i] = s_stampN[i];
        ticks[i] = s_stampTicks[i];
        s_stampN[i] = s_stampTicks[i] = 0;
    }
    full = s_stampFull;
    bytesSame = s_stampBytesSame;
    baseSeen = s_stampBaseSeen;
    sameAndSeen = s_stampSameAndSeen;
    s_stampFull = s_stampBytesSame = s_stampBaseSeen = s_stampSameAndSeen = 0;
}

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
    return s_enabled != 0 && !GfxDiag::Off(GfxDiag::kDlReplayOff);
}

static uint64_t MixBase(uint64_t h, uint32_t v)
{
    h ^= v;
    h *= 0x100000001B3ull;
    return h;
}

static uint64_t BaseStampOf(const Entry& e, const uint32_t* bases, bool replaySpans)
{
    uint64_t h = 14695981039346656037ull;
    const uint16_t used = (replaySpans && e.noCp && (e.usedSlot & 0x8000u)) ? (uint16_t)(e.usedSlot & 0x0FFFu) : 0;
    if (!used)
    {
        for (int i = 0; i < 24; i++) h = MixBase(h, bases[i]);
        return h;
    }
    for (int i = 0; i < 12; i++)
    {
        if ((used & (uint16_t)(1u << i)) == 0) continue;
        h = MixBase(h, bases[i]);
        h = MixBase(h, bases[12 + i]);
    }
    return h;
}

// Wall-clock split for the dl-mesh log line (hash, stamp, replay, run). A list
// would otherwise read the clock four to six times, about 900 lists a frame, so
// it is off unless --perf, SCR_GX_TIMING or A5k profiling asks for it.
static inline uint64_t DlClock(bool on) { return on ? Platform_PerfCounter() : 0; }
static inline void DlAddNs(uint64_t& acc, uint64_t t0)
{
    if (!t0) return;
    static const uint64_t freq = Platform_PerfFrequency();
    if (freq) acc += (Platform_PerfCounter() - t0) * 1000000000ull / freq;
}

bool GxDl_TryReplay(uint32_t addr, uint32_t size)
{
    if (!GxDl_ReplayEnabled() || !size) return false;
    GxStageRegion gxStage(kGxStageDlCheck);   // lookup/hash/stamp; Replay has its own region
    GxStage_NoteDlCall();
    std::optional<GxStageRegion> gxPart;      // the dl-check part running now (perf.h)
    const uint8_t* p = PhysPtr(addr);
    if (!p) return false;

    const bool prof = GfxNative_ProfEnabled();
    const bool timing = prof || Perf_GxTimingOn();
    const uint64_t freq = prof ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };

    s_stats.lookups++;

    gxPart.emplace(kGxStageDlLookup);
    Entry* e = FindEntry(addr, size, false);
    gxPart.reset();
    if (e && e->state == St::Volatile)
    {
        s_stats.misses++;
        return false; // no hash
    }

    // Direct vertices and per-vertex matrix indices live in the list bytes, so a list
    // whose bytes may have changed is hashed again (skipping that drew the previous
    // mesh). "May have changed" is a flush or device write since the last hash
    // (HashSkipOn above); every other call reuses the stored hash.

    // The epoch is advanced before hashing, so a flush during the hash counts as "after"
    // for the next look at this list (flush_track.cpp has the ordering argument).
    // hashEpoch stays 0 when the hash was skipped: entries then keep their older epoch.
    const bool flushCheck = FlushCheckOn();
    const bool hashSkip = !flushCheck && HashSkipOn();
    uint64_t hash = 0, hashEpoch = 0;
    gxPart.emplace(kGxStageDlHash);
    if (hashSkip && e && e->state == St::Ready && e->hashEpoch &&
        !FlushTrack_RangeTouchedSince(addr, size, e->hashEpoch))
    {
        hash = e->hash;
        s_stats.hashSkips++;
        s_stats.hashSkipBytes += size;
    }
    else
    {
        hashEpoch = (flushCheck || hashSkip) ? FlushTrack_Advance() : 0;
        const uint64_t tHash = DlClock(timing);
        hash = HashBlock(p, size);   // ~1 KB lists; Fnv1a ran at ~4 GB/s
        DlAddNs(s_stats.hashNs, tHash);
        s_stats.hashBytes += size;
        if (flushCheck) FlushCheckNote(addr, size, hash, hashEpoch);
    }
    gxPart.reset();

    // Compile sized each draw with the vertex format current then. Under a
    // format of another size the same bytes split into other commands.
    bool fmtOk = true;
    if (e && e->state == St::Ready && e->hash == hash && e->fmtDeps)
    {
        const uint64_t key = FormatKey(e->fmtDeps);
        if (key != e->fmtKey)
        {
            fmtOk = StructureHolds(p, size, e->ir);
            if (fmtOk) e->fmtKey = key;
        }
    }

    if (e && e->state == St::Ready && e->hash == hash && fmtOk)
    {
        if (hashEpoch) e->hashEpoch = hashEpoch;
        VerifyIr(addr, size, p, e->ir, "hit");
        e->lastUse = ++s_useGen;
        e->churn = 0;
        s_stats.hits++;
        const uint64_t t0 = DlClock(timing);
        void* mesh = nullptr;
        bool gpu = false;
        if (MeshOn())
        {
            // A list that produced no GPU buffers still draws from the current
            // vertices. Hashing it again cannot create a mesh.
            if (e->noDraw)
            {
                const uint64_t tReplay = DlClock(timing);
                Replay(addr, p, e->ir, false, false, nullptr);
                DlAddNs(s_stats.replayNs, tReplay);
                if (prof) s_stats.replayCmds += e->ir.size();
                return true;
            }
            // Display-list bytes already matched. Draw the uploaded mesh only
            // while every indexed attribute it was built from is unchanged.
            // A mismatch rebuilds that mesh once. It does not fall back to
            // parsing the list from scratch on later frames.
            gxPart.emplace(kGxStageDlPrep);
            uint32_t bases[24];
            for (int i = 0; i < 12; i++)
            {
                bases[i] = g_gx.cp[CP_ARRAY_BASE + i];
                bases[12 + i] = g_gx.cp[CP_ARRAY_STRIDE + i];
            }
            uint64_t headBits = 0;
            if (const uint8_t* hp = PhysPtr(bases[0]); HostBytesMapped(hp, sizeof(headBits)))
                std::memcpy(&headBits, hp, sizeof(headBits));
            const uint64_t head = MixStamp(headBits, bases[0] ^ ((uint64_t)bases[12] << 32));
            mesh = MeshOf(e, addr, size);
            const uint64_t tStamp = t0;
            const uint32_t mtxA = NativeTransform::Reg(XF_MATINDEX_A);
            const uint32_t mtxB = NativeTransform::Reg(XF_MATINDEX_B);
            const uint32_t liveLo = g_gx.cp[CP_VCD_LO], liveHi = g_gx.cp[CP_VCD_HI];
            const bool kindKnown = e->haveIndexKind && e->vcdLo == liveLo && e->vcdHi == liveHi;
            bool readMem = !kindKnown || e->indexKind == 2;
            const bool replaySpans = e->spanOk != 0;
            // The indexed bytes of a saved mesh did not change while its array
            // bases stayed put. Read them again only after a base moves.
            // Slots the list never indexes are not part of that stamp: their
            // pointers move while the bytes this mesh reads stay put. A list
            // that writes array registers still stamps every slot, because the
            // read address is whatever that write selects.
            const uint64_t baseStamp = BaseStampOf(*e, bases, replaySpans);
            // Same bases is not enough: an array rewritten in place keeps its base.
            // The flush epoch check covers that without re-hashing the bytes.
            const bool skipBytes = e->haveVert && e->baseStamp != 0 && e->baseStamp == baseStamp && replaySpans &&
                                   !SpanBytesTouched(*e);
            // Taken before the bytes are hashed, so a flush during the hash counts as later.
            const uint64_t stampEpoch = skipBytes ? 0 : FlushTrack_Advance();
            const uint64_t vatNow = VatRegsHash();
            const bool fast = skipBytes && e->noCp && e->vatRegs != 0 && e->vatRegs == vatNow;
            t_skipHash = skipBytes && !fast;
            if (replaySpans) s_stats.spanReplay++;
            else s_stats.spanWalk++;
            if (e->spanOk == 2) s_stats.spanTape++;
            gxPart.emplace(kGxStageDlStamp);   // ends the prep part
            const bool stampDiag = g_gxStageProf;
            const int stampWhy = fast ? kStampFast
                                 : skipBytes ? kStampSkipBytes
                                 : !replaySpans ? kStampWalk
                                 : !e->haveVert ? kStampNoVert
                                 : kStampBaseMoved;
            const uint64_t stampT0 = stampDiag ? GxStage_Now() : 0;
            StampResult st;
            if (fast)
            {
                st.any = true;
                st.indexed = e->indexKind == 2;
            }
            else if (replaySpans)
            {
                if (e->spanOk == 2)
                    st = IndexedSourceStamp(p, e->ir, true, false, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                            e->tape.data(), e->tapeDraws.data(), (int)e->tapeDraws.size());
                else
                    st = IndexedSourceStamp(p, e->ir, true, false, e->spanIndex, e->spanRun, e->spanElem, e->spanSlot,
                                            e->spanPacked, e->spanDrawCount, nullptr, nullptr, e->spanDraws);
            }
            else
            {
                st = IndexedSourceStamp(p, e->ir, readMem, true, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                        nullptr, nullptr, -1);
                if (st.indexed && !readMem)
                    st = IndexedSourceStamp(p, e->ir, true, true, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr,
                                            nullptr, nullptr, -1);
                if (t_tape.seen > s_stats.spanSeenMax) s_stats.spanSeenMax = t_tape.seen;
                if (!t_tape.overflow)
                {
                    if (t_tape.spans <= kSpanCap && t_tape.draws <= kSpanCap)
                    {
                        e->spanCount = (uint8_t)t_tape.spans;
                        e->spanDraws = (uint8_t)t_tape.draws;
                        for (int i = 0; i < t_tape.spans; i++)
                        {
                            e->spanIndex[i] = t_tape.span[i].index;
                            e->spanRun[i] = t_tape.span[i].run;
                            e->spanElem[i] = t_tape.span[i].elem;
                            e->spanSlot[i] = t_tape.span[i].slot;
                            e->spanPacked[i] = t_tape.span[i].packed;
                        }
                        for (int i = 0; i < t_tape.draws; i++)
                            e->spanDrawCount[i] = (uint8_t)t_tape.drawCount[i];
                        e->spanOk = 1;
                        if (e->tape.capacity()) std::vector<TapeSpan>().swap(e->tape);
                        if (e->tapeDraws.capacity()) std::vector<uint16_t>().swap(e->tapeDraws);
                    }
                    else
                    {
                        e->tape.assign(t_tape.span.data(), t_tape.span.data() + t_tape.spans);
                        e->tapeDraws.assign(t_tape.drawCount.data(), t_tape.drawCount.data() + t_tape.draws);
                        e->spanOk = 2;
                    }
                }
                else
                {
                    DropSpans(*e);
                    s_stats.spanOverflow++;
                }
            }
            if (stampDiag)
            {
                s_stampN[stampWhy]++;
                s_stampTicks[stampWhy] += GxStage_Now() - stampT0;
                if (stampWhy >= kStampBaseMoved)
                {
                    s_stampFull++;
                    const bool same = st.any && e->byteHash != 0 && st.bytes == e->byteHash;
                    bool seen = false;
                    for (int i = 0; i < 4; i++) seen = seen || (e->diagBase[i] != 0 && e->diagBase[i] == baseStamp);
                    s_stampBytesSame += same;
                    s_stampBaseSeen += seen;
                    s_stampSameAndSeen += same && seen;
                    e->diagBase[e->diagBaseN++ & 3] = baseStamp;
                }
            }
            e->haveIndexKind = 1;
            e->vcdLo = liveLo;
            e->vcdHi = liveHi;
            e->indexKind = st.indexed ? 2 : 1;
            t_skipHash = false;
            if (e->spanOk && (e->usedSlot & 0x8000u) == 0)
            {
                uint16_t used = 0;
                if (e->spanOk == 2)
                {
                    for (const TapeSpan& s : e->tape)
                        if (s.slot < 12 && s.run)
                            used = (uint16_t)(used | (uint16_t)(1u << s.slot));
                }
                else
                {
                    for (int i = 0; i < e->spanCount; i++)
                        if (e->spanSlot[i] < 12 && e->spanRun[i])
                            used = (uint16_t)(used | (uint16_t)(1u << e->spanSlot[i]));
                }
                e->usedSlot = (uint16_t)(0x8000u | used);
            }
            if (!fast && !skipBytes && st.any)
            {
                e->byteHash = st.bytes;
                // The ranges the stamp just read, at the bases it read them from.
                e->bytesEpoch = stampEpoch;
                std::memcpy(e->spanLo, t_spanLo, sizeof(e->spanLo));
                std::memcpy(e->spanHi, t_spanHi, sizeof(e->spanHi));
                e->baseStamp = BaseStampOf(*e, bases, e->spanOk != 0);
            }
            if (!fast && st.any) e->vatRegs = vatNow;
            const uint64_t bytes = (fast || skipBytes) ? e->byteHash : st.bytes;
            const uint64_t vert = fast ? e->vertStamp : (st.any ? StampKey(st.vat, bytes) : 0);
            const bool mtxSame = e->haveMtx && e->bakedMtxA == mtxA && e->bakedMtxB == mtxB;
            const bool quick = mesh && Render_DlHasBuffers(mesh) && e->haveVert && e->vertStamp == vert && mtxSame;
            uint64_t stamp = 0;
            FirstDraw first{};
            if (quick)
            {
                gpu = true;
                e->unstable = 0;
            }
            else
            {
                if (mesh) Render_DlBuildBegin(mesh);
                e->trust = 0;
                e->unstable = 0;
                e->haveVert = 0;
                e->haveMtx = 0;
                s_stats.rebuild++;
            }
            if (gpu) s_stats.reuse++;
            DlAddNs(s_stats.stampNs, tStamp);
            gxPart.reset();
            const uint64_t tReplay = DlClock(timing);
            Replay(addr, p, e->ir, gpu, !gpu && !quick, mesh);
            DlAddNs(s_stats.replayNs, tReplay);
            if (!gpu && !quick && mesh)
            {
                GxStageRegion gxPost(kGxStageDlPost);
                Render_DlCommit(mesh, stamp);
                e->vertStamp = vert;
                e->bakedMtxA = mtxA;
                e->bakedMtxB = mtxB;
                e->haveMtx = 1;
                e->haveVert = 1;
                e->noDraw = Render_DlHasBuffers(mesh) ? 0 : 1;
                if (!e->noDraw)
                {
                    NoteFirstDraw(p, e->ir, &first);
                    if (first.ok) Render_DlRemember(mesh, bases, head, first.l, (uint32_t)(first.data - p));
                }
            }
            if ((s_stats.hits & 1048575u) == 0)
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} runMs {:.1f} stampMs {:.1f} hashMB {:.1f} spanReplay {} spanWalk {} spanOverflow {} spanTape {} spanSeenMax {} hashSkip {} ({:.1f} MB)", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.runNs / 1e6, s_stats.stampNs / 1e6, s_stats.hashBytes / 1e6,
                         s_stats.spanReplay, s_stats.spanWalk, s_stats.spanOverflow, s_stats.spanTape, s_stats.spanSeenMax,
                         s_stats.hashSkips, s_stats.hashSkipBytes / 1e6);
        }
        else
            Replay(addr, p, e->ir, false, false, nullptr);
        if (prof) s_stats.replayCmds += e->ir.size();
        return true;
    }

    if (e && e->state == St::Ready && (e->hash != hash || !fmtOk))
    {
        // Same commands, new vertices or constants. Replaying the IR reads the
        // current bytes. Marking the list volatile made every later frame parse
        // it from scratch, which is the Aquarium Park stall.
        if (fmtOk && e->churn < 3 && StructureHolds(p, size, e->ir))
        {
            e->hash = hash;
            e->hashEpoch = hashEpoch;
            e->trust = 0;
            e->churn = 0;
            e->unstable = 1;
            e->noDraw = 0;
            e->lastUse = ++s_useGen;
            s_stats.hits++;
            s_stats.reuse++;
            // e->hash now names these bytes, so the IR must hold their values
            // for the next hit (which replays the IR, not the list).
            RefreshIr(p, e->ir);
            e->fmtKey = FormatKey(e->fmtDeps);
            VerifyIr(addr, size, p, e->ir, "refresh");
            // Do not drop the mesh. Dropping it made the next hash match allocate
            // a new buffer, and Aquarium Park did that for thousands of lists a frame.
            e->drawHash = 0;
            e->haveVert = 0;
            e->haveMtx = 0;
            DropSpans(*e);
            const uint64_t tReplay = DlClock(timing);
            Replay(addr, p, e->ir, false, false, nullptr, true);
            DlAddNs(s_stats.replayNs, tReplay);
            if ((s_stats.hits & 1048575u) == 0)
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} runMs {:.1f} stampMs {:.1f} hashMB {:.1f} spanReplay {} spanWalk {} spanOverflow {} spanTape {} spanSeenMax {} hashSkip {} ({:.1f} MB)", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.runNs / 1e6, s_stats.stampNs / 1e6, s_stats.hashBytes / 1e6,
                         s_stats.spanReplay, s_stats.spanWalk, s_stats.spanOverflow, s_stats.spanTape, s_stats.spanSeenMax,
                         s_stats.hashSkips, s_stats.hashSkipBytes / 1e6);
            return true;
        }
        // Same bytes under the other vertex format: the IR kept from it still fits.
        if (!fmtOk && !e->altIr.empty() && StructureHolds(p, size, e->altIr))
        {
            std::swap(e->ir, e->altIr);
            NoteFormat(*e);
            e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
            e->noCp = IrHasCp(e->ir) ? 0 : 1;
            e->trust = 0;
            e->churn = 0;
            e->unstable = 1;
            e->noDraw = 0;
            e->lastUse = ++s_useGen;
            s_stats.hits++;
            s_stats.reuse++;
            // The kept IR holds the values of the bytes it was last checked against.
            RefreshIr(p, e->ir);
            VerifyIr(addr, size, p, e->ir, "format-swap");
            // Keep the mesh object (as the payload refresh above does); the stamp of
            // the new layout rebuilds its contents.
            e->drawHash = 0;
            e->haveVert = 0;
            e->haveMtx = 0;
            e->haveIndexKind = 0;
            e->watchOk = 0;
            DropSpans(*e);
            const uint64_t tReplay = DlClock(timing);
            Replay(addr, p, e->ir, false, false, nullptr, true);
            DlAddNs(s_stats.replayNs, tReplay);
            return true;
        }
        // The command layout changed, so the old IR cannot be replayed. Parsing
        // the list from scratch on this path is the Aquarium Park stall: the
        // timed replay of a compiled program stays under a millisecond, and the
        // full parse does not. Compile the new layout and replay it.
        std::vector<Rec> learned;
        Render_DlDrop(addr, size);
        e->mesh = nullptr;
        e->drawHash = 0;
        e->haveVert = 0;
        e->haveMtx = 0;
        e->haveIndexKind = 0;
        e->watchOk = 0;
        DropSpans(*e);
        // A format switch keeps the old IR for the switch back; new bytes make it stale.
        if (!fmtOk) e->altIr = std::move(e->ir);
        else e->altIr.clear();
        e->ir.clear();
        e->trust = 0;
        e->noDraw = 0;
        e->unstable = 1;
        e->hash = hash;
        e->hashEpoch = hashEpoch;
        e->lastUse = ++s_useGen;
        if (Compile(p, size, learned))
        {
            e->ir = std::move(learned);
            NoteFormat(*e);
            e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
            e->noCp = IrHasCp(e->ir) ? 0 : 1;
            e->state = St::Ready;
            e->churn = 0;
            s_stats.hits++;
            s_stats.compiles++;
            const uint64_t tReplay = DlClock(timing);
            Replay(addr, p, e->ir, false, false, nullptr, true);
            DlAddNs(s_stats.replayNs, tReplay);
            return true;
        }
        e->state = St::Volatile;
        s_stats.misses++;
        return false;
    }

    if (e && e->state == St::Fingerprint)
    {
        if (e->hash != hash)
        {
            std::vector<Rec> learned;
            const uint64_t tC = prof ? Platform_PerfCounter() : 0;
            const bool ok = e->churn < 3 && Compile(p, size, learned);
            if (prof) s_stats.compileNs += nsSince(tC);
            s_stats.misses++;
            if (ok)
            {
                s_stats.compiles++;
                e->haveIndexKind = 0;
                e->watchOk = 0;
                e->ir = std::move(learned);
                NoteFormat(*e);
                e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
                e->noCp = IrHasCp(e->ir) ? 0 : 1;
                e->hash = hash;
                e->hashEpoch = hashEpoch;
                e->state = St::Ready;
                e->trust = 0;
                // Leave churn alone. This compile runs between structure failures
                // of a list whose layout changes every frame. Zeroing it here kept
                // those lists hashing and recompiling forever (Aquarium Park),
                // instead of going volatile after three real failures.
                e->unstable = 1;
                e->noDraw = 0;
                e->lastUse = ++s_useGen;
                Replay(addr, p, e->ir, false, false, nullptr, true);
                return true;
            }
            e->hash = hash;
            e->hashEpoch = hashEpoch;
            e->lastUse = ++s_useGen;
            e->state = St::Volatile;
            return false;
        }
        // Second identical call. Replay the program just compiled instead of
        // parsing the same bytes again in RunCommands.
        std::vector<Rec> ir;
        const uint64_t tC = prof ? Platform_PerfCounter() : 0;
        const bool ok = Compile(p, size, ir);
        if (prof) s_stats.compileNs += nsSince(tC);
        if (ok)
        {
            s_stats.compiles++;
            s_stats.hits++;
            e->haveIndexKind = 0;
            e->watchOk = 0;
            e->ir = std::move(ir);
            NoteFormat(*e);
            e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
            e->noCp = IrHasCp(e->ir) ? 0 : 1;
            e->state = St::Ready;
            e->lastUse = ++s_useGen;
            const uint64_t tReplay = DlClock(timing);
            Replay(addr, p, e->ir, false, false, nullptr, false);
            DlAddNs(s_stats.replayNs, tReplay);
            return true;
        }
        s_stats.misses++;
        e->state = St::Volatile;
        return false;
    }

    // First sight. A fingerprint that returned false made RunCommands parse the
    // list, and a full probe window evicted that entry before the next frame, so
    // Aquarium Park paid the full parse every frame (runMs, not replayMs).
    Entry* slot = e ? e : FindEntry(addr, size, true);
    if (!slot)
    {
        s_stats.misses++;
        return false;
    }
    // The probe victim is a different list. Drop its GPU buffers before the slot
    // is overwritten, or that address stays in the mesh map until the process exits.
    if (slot->state != St::Empty && (slot->addr != addr || slot->size != size))
    {
        Render_DlDrop(slot->addr, slot->size);
        slot->mesh = nullptr;
        slot->haveVert = 0;
        slot->haveMtx = 0;
        DropSpans(*slot);
    }
    std::vector<Rec> ir;
    if (!Compile(p, size, ir))
    {
        slot->addr = addr;
        slot->size = size;
        s_cacheKeys[slot - s_cache] = { addr, size };
        slot->hash = hash;
        slot->hashEpoch = hashEpoch;
        slot->lastUse = ++s_useGen;
        slot->state = St::Volatile;
        slot->trust = 0;
        slot->churn = 0;
        slot->unstable = 0;
        slot->noDraw = 0;
        if (slot->mesh)
            Render_DlDrop(slot->addr, slot->size);
        slot->mesh = nullptr;
        slot->drawHash = 0;
        slot->haveVert = 0;
        slot->haveMtx = 0;
        slot->haveIndexKind = 0;
        slot->watchOk = 0;
        DropSpans(*slot);
        slot->ir.clear();
        s_stats.misses++;
        return false;
    }
    slot->addr = addr;
    slot->size = size;
    s_cacheKeys[slot - s_cache] = { addr, size };
    slot->hash = hash;
    slot->hashEpoch = hashEpoch;
    slot->lastUse = ++s_useGen;
    slot->state = St::Ready;
    slot->trust = 0;
    slot->churn = 0;
    slot->unstable = 0;
    slot->noDraw = 0;
    if (slot->mesh)
        Render_DlDrop(slot->addr, slot->size);
    slot->mesh = nullptr;
    slot->drawHash = 0;
    slot->haveVert = 0;
    slot->haveMtx = 0;
    slot->haveIndexKind = 0;
    slot->watchOk = 0;
    DropSpans(*slot);
    slot->altIr.clear();
    slot->ir = std::move(ir);
    NoteFormat(*slot);
    slot->largeOnly = IrHasSmallDraw(slot->ir) ? 0 : 1;
    slot->noCp = IrHasCp(slot->ir) ? 0 : 1;
    s_stats.compiles++;
    s_stats.hits++;
    const uint64_t tReplay = DlClock(timing);
    Replay(addr, p, slot->ir, false, false, nullptr, false);
    DlAddNs(s_stats.replayNs, tReplay);
    return true;
}

const DlReplayStats& GxDl_Stats() { return s_stats; }
void GxDl_NoteRunNs(uint64_t ns) { s_stats.runNs += ns; }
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
