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

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <vector>

static uint32_t s_replayActiveAddr = 0;

namespace
{
constexpr uint32_t kCacheSlots = 16384;
constexpr uint32_t kProbe = 32;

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

struct Entry
{
    uint32_t addr = 0;
    uint32_t size = 0;
    uint64_t hash = 0;
    uint64_t drawHash = 0; // vertex bytes the GPU mesh was built from; 0 = none
    uint64_t lastUse = 0;
    St state = St::Empty;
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
uint64_t s_useGen = 1;
DlReplayStats s_stats;
int s_enabled = -1;

inline uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
inline uint32_t BE32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

// Vertex bytes inside the display list. XF/BP/CP constants are not included, so a
// list whose matrices changed can keep the mesh it already uploaded.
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

// Command layout still matches the compiled IR. Payloads (vertices, BP, XF)
// may differ; those are read from the current bytes on a live replay.
bool StructureHolds(const uint8_t* p, uint32_t n, const std::vector<Rec>& ir)
{
    if (ir.empty()) return false;
    for (const Rec& r : ir)
    {
        switch (r.kind)
        {
        case Kind::Cp:
            // The register value (matrix index, array base) changes without moving
            // any later command. A VAT/VCD change that resizes a draw moves the
            // following opcode, which the draw check rejects.
            if ((size_t)r.off + 6 > n || p[r.off] != 0x08 || p[r.off + 1] != r.cpReg) return false;
            break;
        case Kind::Xf:
        {
            if (r.off < 5 || (size_t)r.off + r.len > n || p[r.off - 5] != 0x10) return false;
            const uint32_t w = BE32(p + r.off - 4);
            if ((((w >> 16) & 0xF) + 1) != r.b) return false;
            break;
        }
        case Kind::XfIdx:
            if ((size_t)r.off + 5 > n || p[r.off] != r.op) return false;
            break;
        case Kind::BpRun:
            if ((size_t)r.off + r.len > n || (r.len % 5) != 0) return false;
            for (uint32_t i = 0; i < r.len; i += 5)
                if (p[r.off + i] != 0x61) return false;
            break;
        case Kind::Draw:
            if (r.off < 3 || (size_t)r.off + r.len > n) return false;
            if (p[r.off - 3] != r.op) return false;
            if (BE16(p + r.off - 2) != (uint16_t)r.a) return false;
            break;
        }
    }
    return true;
}

void Replay(uint32_t dlAddr, const uint8_t* base, const std::vector<Rec>& ir, bool useGpu, bool fill, void* mesh,
            bool livePayload = false, bool gpuLarge = false)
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
    // array walk; both were multi-millisecond on a heavy copy. Vertex stamps are
    // not re-checked here: that walk is what dropped Tropical Resort off the GPU
    // mesh and back onto a software replay every frame.
    if (MeshOn() && e && e->state == St::Ready && e->trust)
    {
        void* mesh = MeshOf(e, addr, size);
        if (e->noDraw || Render_DlHasBuffers(mesh))
        {
            e->trust--;
            e->lastUse = ++s_useGen;
            s_stats.hits++;
            s_stats.reuse++;
            Replay(addr, p, e->ir, Render_DlHasBuffers(mesh), false, mesh);
            if ((s_stats.hits & 4095u) == 0)
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} runMs {:.1f} stampMs {:.1f} hashMB {:.1f}", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.runNs / 1e6, s_stats.stampNs / 1e6, s_stats.hashBytes / 1e6);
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
        e->churn = 0;
        s_stats.hits++;
        const uint64_t t0 = Platform_PerfCounter();
        const uint64_t freqAll = Platform_PerfFrequency();
        void* mesh = nullptr;
        bool gpu = false;
        if (MeshOn())
        {
            // Display-list bytes already matched. Draw the uploaded mesh. A vertex
            // stamp here forced a software replay on every static Tropical Resort
            // list (2.5 GHz heavy gap ~22 ms, 30 unique). The mesh is rebuilt only
            // when this list has no buffers yet.
            uint32_t bases[24];
            for (int i = 0; i < 12; i++)
            {
                bases[i] = g_gx.cp[CP_ARRAY_BASE + i];
                bases[12 + i] = g_gx.cp[CP_ARRAY_STRIDE + i];
            }
            uint64_t headBits = 0;
            if (const uint8_t* hp = PhysPtr(bases[0]))
                std::memcpy(&headBits, hp, sizeof(headBits));
            const uint64_t head = MixStamp(headBits, bases[0] ^ ((uint64_t)bases[12] << 32));
            mesh = MeshOf(e, addr, size);
            const uint64_t tStamp = t0;
            const bool quick = mesh && Render_DlHasBuffers(mesh);
            uint64_t stamp = 0;
            FirstDraw first{};
            if (quick)
            {
                gpu = true;
                e->trust = 3;
                e->unstable = 0;
            }
            else
            {
                if (mesh) Render_DlBuildBegin(mesh);
                e->trust = 3;
                e->unstable = 0;
                s_stats.rebuild++;
            }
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
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} runMs {:.1f} stampMs {:.1f} hashMB {:.1f}", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.runNs / 1e6, s_stats.stampNs / 1e6, s_stats.hashBytes / 1e6);
        }
        else
            Replay(addr, p, e->ir, false, false, nullptr);
        if (prof) s_stats.replayCmds += e->ir.size();
        return true;
    }

    if (e && e->state == St::Ready && e->hash != hash)
    {
        // Same commands, new vertices or constants. Replaying the IR reads the
        // current bytes. Marking the list volatile made every later frame parse
        // it from scratch, which is the Aquarium Park stall.
        if (e->churn < 3 && StructureHolds(p, size, e->ir))
        {
            e->hash = hash;
            e->trust = 0;
            e->churn = 0;
            e->unstable = 1;
            e->noDraw = 0;
            e->lastUse = ++s_useGen;
            s_stats.hits++;
            s_stats.reuse++;
            for (Rec& r : e->ir)
                if (r.kind == Kind::Cp) r.a = BE32(p + r.off + 2);
            // Do not drop the mesh. Dropping it made the next hash match allocate
            // a new buffer, and Aquarium Park did that for thousands of lists a frame.
            e->drawHash = 0;
            const uint64_t tReplay = Platform_PerfCounter();
            const uint64_t freqAll = Platform_PerfFrequency();
            Replay(addr, p, e->ir, false, false, nullptr, true);
            if (freqAll) s_stats.replayNs += (Platform_PerfCounter() - tReplay) * 1000000000ull / freqAll;
            if ((s_stats.hits & 4095u) == 0)
                LOG_INFO("dl-mesh: reuse {} rebuild {} hashMs {:.1f} replayMs {:.1f} runMs {:.1f} stampMs {:.1f} hashMB {:.1f}", s_stats.reuse,
                         s_stats.rebuild, s_stats.hashNs / 1e6, s_stats.replayNs / 1e6, s_stats.runNs / 1e6, s_stats.stampNs / 1e6, s_stats.hashBytes / 1e6);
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
        e->ir.clear();
        e->trust = 0;
        e->noDraw = 0;
        e->unstable = 1;
        e->hash = hash;
        e->lastUse = ++s_useGen;
        if (Compile(p, size, learned))
        {
            e->ir = std::move(learned);
            e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
            e->state = St::Ready;
            e->churn = 0;
            s_stats.hits++;
            s_stats.compiles++;
            const uint64_t tReplay = Platform_PerfCounter();
            const uint64_t freqAll = Platform_PerfFrequency();
            Replay(addr, p, e->ir, false, false, nullptr, true);
            if (freqAll) s_stats.replayNs += (Platform_PerfCounter() - tReplay) * 1000000000ull / freqAll;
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
                e->ir = std::move(learned);
                e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
                e->hash = hash;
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
            e->ir = std::move(ir);
            e->largeOnly = IrHasSmallDraw(e->ir) ? 0 : 1;
            e->state = St::Ready;
            e->lastUse = ++s_useGen;
            const uint64_t tReplay = Platform_PerfCounter();
            const uint64_t freqAll = Platform_PerfFrequency();
            Replay(addr, p, e->ir, false, false, nullptr, false);
            if (freqAll) s_stats.replayNs += (Platform_PerfCounter() - tReplay) * 1000000000ull / freqAll;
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
    std::vector<Rec> ir;
    if (!Compile(p, size, ir))
    {
        slot->addr = addr;
        slot->size = size;
        slot->hash = hash;
        slot->lastUse = ++s_useGen;
        slot->state = St::Volatile;
        slot->trust = 0;
        slot->churn = 0;
        slot->unstable = 0;
        slot->noDraw = 0;
        slot->mesh = nullptr;
        slot->drawHash = 0;
        slot->ir.clear();
        s_stats.misses++;
        return false;
    }
    slot->addr = addr;
    slot->size = size;
    slot->hash = hash;
    slot->lastUse = ++s_useGen;
    slot->state = St::Ready;
    slot->trust = 0;
    slot->churn = 0;
    slot->unstable = 0;
    slot->noDraw = 0;
    slot->mesh = nullptr;
    slot->drawHash = 0;
    slot->ir = std::move(ir);
    slot->largeOnly = IrHasSmallDraw(slot->ir) ? 0 : 1;
    s_stats.compiles++;
    s_stats.hits++;
    const uint64_t tReplay = Platform_PerfCounter();
    const uint64_t freqAll = Platform_PerfFrequency();
    Replay(addr, p, slot->ir, false, false, nullptr, false);
    if (freqAll) s_stats.replayNs += (Platform_PerfCounter() - tReplay) * 1000000000ull / freqAll;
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
