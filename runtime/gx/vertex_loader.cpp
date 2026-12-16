// GX vertex stream → HostVertex (D3D11) or packed NativeVertex::Layout (Vulkan A7i).
//
// Hot path: per draw, attribute formats are fixed, so all per-format decisions are
// hoisted out of the vertex loop into small specialised readers. A7i shares the
// same fetch/convert path; only the per-vertex write target differs.
#include "vertex_loader.h"
#include "host_vtx_cache.h"
#include "gfx_native.h"
#include "../kernel/memory.h"
#include "../render/native_vertex_layout.h"

#include <cstdlib>
#include <cstring>

static inline uint16_t BE16(const uint8_t* p) { return (uint16_t)((p[0] << 8) | p[1]); }
static inline uint32_t BE32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
static inline float BEF(const uint8_t* p)
{
    uint32_t u = BE32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static const uint8_t kCompSize[8] = {1, 1, 2, 2, 4, 0, 0, 0};
static const uint8_t kColorSize[8] = {2, 3, 4, 2, 3, 4, 0, 0};

uint32_t VertexLoader_Components(const VertexLayout& l)
{
    uint32_t c = 0;
    if (l.posCnt) c |= VC_POS3;
    if (l.nrm) c |= VC_NRM;
    if (l.nrm && l.nrmCnt) c |= VC_NBT;
    if (l.col[0]) c |= VC_COL0;
    if (l.col[1]) c |= VC_COL1;
    if (l.posMtxIdx) c |= VC_POSMTX;
    for (int i = 0; i < 8; i++)
    {
        if (l.tex[i]) c |= VC_TEX0 << i;
        if (l.texMtxIdx[i]) c |= VC_TEXMTX0 << i;
    }
    return c;
}

void GX_ComputeLayoutFromWords(uint32_t lo, uint32_t hi, uint32_t a, uint32_t b, uint32_t c, VertexLayout& l)
{
    std::memset(&l, 0, sizeof(l));
    l.posMtxIdx = (uint8_t)(lo & 1);
    for (int i = 0; i < 8; i++) l.texMtxIdx[i] = (uint8_t)((lo >> (1 + i)) & 1);
    l.pos = (uint8_t)((lo >> 9) & 3);
    l.nrm = (uint8_t)((lo >> 11) & 3);
    l.col[0] = (uint8_t)((lo >> 13) & 3);
    l.col[1] = (uint8_t)((lo >> 15) & 3);
    for (int i = 0; i < 8; i++) l.tex[i] = (uint8_t)((hi >> (2 * i)) & 3);

    l.posCnt = (uint8_t)(a & 1);
    l.posFmt = (uint8_t)((a >> 1) & 7);
    l.posShift = (uint8_t)((a >> 4) & 31);
    l.nrmCnt = (uint8_t)((a >> 9) & 1);
    l.nrmFmt = (uint8_t)((a >> 10) & 7);
    l.colCnt[0] = (uint8_t)((a >> 13) & 1);
    l.colFmt[0] = (uint8_t)((a >> 14) & 7);
    l.colCnt[1] = (uint8_t)((a >> 17) & 1);
    l.colFmt[1] = (uint8_t)((a >> 18) & 7);
    l.texCnt[0] = (uint8_t)((a >> 21) & 1);
    l.texFmt[0] = (uint8_t)((a >> 22) & 7);
    l.texShift[0] = (uint8_t)((a >> 25) & 31);
    l.byteDequant = (a >> 30) & 1;
    l.nrmIndex3 = (uint8_t)((a >> 31) & 1);
    l.texCnt[1] = (uint8_t)(b & 1);
    l.texFmt[1] = (uint8_t)((b >> 1) & 7);
    l.texShift[1] = (uint8_t)((b >> 4) & 31);
    l.texCnt[2] = (uint8_t)((b >> 9) & 1);
    l.texFmt[2] = (uint8_t)((b >> 10) & 7);
    l.texShift[2] = (uint8_t)((b >> 13) & 31);
    l.texCnt[3] = (uint8_t)((b >> 18) & 1);
    l.texFmt[3] = (uint8_t)((b >> 19) & 7);
    l.texShift[3] = (uint8_t)((b >> 22) & 31);
    l.texCnt[4] = (uint8_t)((b >> 27) & 1);
    l.texFmt[4] = (uint8_t)((b >> 28) & 7);
    l.texShift[4] = (uint8_t)(c & 31);
    l.texCnt[5] = (uint8_t)((c >> 5) & 1);
    l.texFmt[5] = (uint8_t)((c >> 6) & 7);
    l.texShift[5] = (uint8_t)((c >> 9) & 31);
    l.texCnt[6] = (uint8_t)((c >> 14) & 1);
    l.texFmt[6] = (uint8_t)((c >> 15) & 7);
    l.texShift[6] = (uint8_t)((c >> 18) & 31);
    l.texCnt[7] = (uint8_t)((c >> 23) & 1);
    l.texFmt[7] = (uint8_t)((c >> 24) & 7);
    l.texShift[7] = (uint8_t)((c >> 27) & 31);

    uint32_t size = 0;
    size += l.posMtxIdx;
    for (int i = 0; i < 8; i++) size += l.texMtxIdx[i];
    auto attrSize = [](uint8_t type, uint32_t direct) -> uint32_t {
        switch (type)
        {
        case 1: return direct;
        case 2: return 1;
        case 3: return 2;
        default: return 0;
        }
    };
    size += attrSize(l.pos, kCompSize[l.posFmt] * (l.posCnt ? 3u : 2u));
    if (l.nrm)
    {
        uint32_t n = l.nrmCnt ? 9u : 3u;
        if (l.nrm == 1)
            size += kCompSize[l.nrmFmt] * n;
        else
            size += (l.nrm == 2 ? 1u : 2u) * ((l.nrmCnt && l.nrmIndex3) ? 3u : 1u);
    }
    for (int i = 0; i < 2; i++) size += attrSize(l.col[i], kColorSize[l.colFmt[i]]);
    for (int i = 0; i < 8; i++)
        size += attrSize(l.tex[i], kCompSize[l.texFmt[i]] * (l.texCnt[i] ? 2u : 1u));
    l.size = size;
}

typedef void (*CompReader)(const uint8_t* p, float* out, float scale);

template <int FMT>
static inline float ReadOne(const uint8_t* p, int i, float scale)
{
    if constexpr (FMT == 0) return (float)p[i] * scale;
    else if constexpr (FMT == 1) return (float)(int8_t)p[i] * scale;
    else if constexpr (FMT == 2) return (float)BE16(p + 2 * i) * scale;
    else if constexpr (FMT == 3) return (float)(int16_t)BE16(p + 2 * i) * scale;
    else return BEF(p + 4 * i);
}

template <int FMT, int N>
static void ReadComps(const uint8_t* p, float* out, float scale)
{
    out[0] = ReadOne<FMT>(p, 0, scale);
    if constexpr (N > 1) out[1] = ReadOne<FMT>(p, 1, scale);
    if constexpr (N > 2) out[2] = ReadOne<FMT>(p, 2, scale);
}

template <int N>
static CompReader GetReaderN(uint32_t fmt)
{
    switch (fmt)
    {
    case 0: return ReadComps<0, N>;
    case 1: return ReadComps<1, N>;
    case 2: return ReadComps<2, N>;
    case 3: return ReadComps<3, N>;
    default: return ReadComps<4, N>;
    }
}

static CompReader GetReader(uint32_t fmt, uint32_t n)
{
    return n == 1 ? GetReaderN<1>(fmt) : n == 2 ? GetReaderN<2>(fmt) : GetReaderN<3>(fmt);
}

static inline uint32_t ReadColor(const uint8_t* p, uint32_t fmt)
{
    uint32_t r, g, b, a;
    switch (fmt)
    {
    case 0:
    {
        uint16_t v = BE16(p);
        r = (v >> 11) & 31;
        g = (v >> 5) & 63;
        b = v & 31;
        r = (r << 3) | (r >> 2);
        g = (g << 2) | (g >> 4);
        b = (b << 3) | (b >> 2);
        a = 255;
        break;
    }
    case 1:
    case 2:
        r = p[0];
        g = p[1];
        b = p[2];
        a = 255;
        break;
    case 3:
    {
        uint16_t v = BE16(p);
        r = ((v >> 12) & 15) * 17;
        g = ((v >> 8) & 15) * 17;
        b = ((v >> 4) & 15) * 17;
        a = (v & 15) * 17;
        break;
    }
    case 4:
    {
        uint32_t v = ((uint32_t)p[0] << 16) | (p[1] << 8) | p[2];
        r = (v >> 18) & 63;
        g = (v >> 12) & 63;
        b = (v >> 6) & 63;
        a = v & 63;
        r = (r << 2) | (r >> 4);
        g = (g << 2) | (g >> 4);
        b = (b << 2) | (b >> 4);
        a = (a << 2) | (a >> 4);
        break;
    }
    default:
    {
        uint32_t v;
        memcpy(&v, p, 4);
        return v; // RGBA8 bytes already R,G,B,A
    }
    }
    return r | (g << 8) | (b << 16) | (a << 24);
}

struct Array
{
    const uint8_t* base;
    uint32_t stride;
};

static const uint8_t kZeroGuest[64] = {};

// Indexed arrays are not bounds-checked by PhysPtr. A null index (0xFF/0xFFFF)
// times the stride can land past MEM1; callers read the pointer before they skip.
static const uint8_t* IndexedAt(const uint8_t* base, uint32_t idx, uint32_t stride, uint32_t nbytes)
{
    if (!base || !nbytes || nbytes > sizeof(kZeroGuest)) return kZeroGuest;
    if (stride && idx > 0xFFFFFFFFu / stride) return kZeroGuest;
    const uint8_t* p = base + (size_t)idx * stride;
    return HostBytesMapped(p, nbytes) ? p : kZeroGuest;
}

static inline const uint8_t* Fetch(uint8_t type, const uint8_t*& s, const Array& arr, uint32_t directSize,
                                   bool* nullIndex)
{
    if (type == 1)
    {
        const uint8_t* p = s;
        s += directSize;
        return p;
    }
    uint32_t idx;
    if (type == 2)
    {
        idx = *s++;
        *nullIndex = idx == 0xFF;
    }
    else
    {
        idx = BE16(s);
        s += 2;
        *nullIndex = idx == 0xFFFF;
    }
    return IndexedAt(arr.base, idx, arr.stride, directSize ? directSize : 1);
}

// Sink writes converted attributes. HostVertex path writes every field; packed path
// writes only offsets present in NativeVertex::Layout.
struct HostSink
{
    HostVertex* out = nullptr;
    HostVertex* cur = nullptr;

    void Begin(uint32_t v)
    {
        cur = &out[v];
    }
    void WriteMtx(uint32_t m0, uint32_t m1, uint32_t m2)
    {
        cur->mtx[0] = m0;
        cur->mtx[1] = m1;
        cur->mtx[2] = m2;
    }
    void WritePos(const float* p)
    {
        cur->pos[0] = p[0];
        cur->pos[1] = p[1];
        cur->pos[2] = p[2];
    }
    void WriteNrm(const float* p)
    {
        cur->nrm[0] = p[0];
        cur->nrm[1] = p[1];
        cur->nrm[2] = p[2];
    }
    void WriteBin(const float* p)
    {
        cur->bin[0] = p[0];
        cur->bin[1] = p[1];
        cur->bin[2] = p[2];
    }
    void WriteTan(const float* p)
    {
        cur->tan[0] = p[0];
        cur->tan[1] = p[1];
        cur->tan[2] = p[2];
    }
    void WriteCol(int c, uint32_t rgba)
    {
        cur->col[c] = rgba;
    }
    void WriteTex(int t, const float* uv)
    {
        cur->tex[t][0] = uv[0];
        cur->tex[t][1] = uv[1];
    }
};

struct PackedSink
{
    uint8_t* base = nullptr;
    uint32_t stride = 0;
    uint8_t* cur = nullptr;
    uint16_t offPos = 0xFFFF, offNrm = 0xFFFF, offBin = 0xFFFF, offTan = 0xFFFF;
    uint16_t offCol0 = 0xFFFF, offCol1 = 0xFFFF, offMtx = 0xFFFF;
    uint16_t offTex[8] = {0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF};
    bool skipVertMemset = false; // A161

    explicit PackedSink(const NativeVertex::Layout& native, void* outBytes, bool a161SkipMemset)
    {
        base = static_cast<uint8_t*>(outBytes);
        stride = native.stride;
        skipVertMemset = a161SkipMemset;
        for (uint32_t i = 0; i < native.attrCount; i++)
        {
            const auto& a = native.attrs[i];
            switch (a.semantic)
            {
            case NativeVertex::Semantic::Position: offPos = a.offset; break;
            case NativeVertex::Semantic::Normal: offNrm = a.offset; break;
            case NativeVertex::Semantic::Binormal: offBin = a.offset; break;
            case NativeVertex::Semantic::Tangent: offTan = a.offset; break;
            case NativeVertex::Semantic::Color0: offCol0 = a.offset; break;
            case NativeVertex::Semantic::Color1: offCol1 = a.offset; break;
            case NativeVertex::Semantic::TexCoord0: offTex[0] = a.offset; break;
            case NativeVertex::Semantic::TexCoord1: offTex[1] = a.offset; break;
            case NativeVertex::Semantic::TexCoord2: offTex[2] = a.offset; break;
            case NativeVertex::Semantic::TexCoord3: offTex[3] = a.offset; break;
            case NativeVertex::Semantic::TexCoord4: offTex[4] = a.offset; break;
            case NativeVertex::Semantic::TexCoord5: offTex[5] = a.offset; break;
            case NativeVertex::Semantic::TexCoord6: offTex[6] = a.offset; break;
            case NativeVertex::Semantic::TexCoord7: offTex[7] = a.offset; break;
            case NativeVertex::Semantic::MatrixIndices: offMtx = a.offset; break;
            }
        }
    }

    void Begin(uint32_t v)
    {
        cur = base + (size_t)v * stride;
        // A161: GeomAppendPacked vector::resize already value-initializes new bytes.
        // Per-vertex memset was a full second pass over every packed vertex.
        if (!skipVertMemset)
            std::memset(cur, 0, stride);
    }
    void WriteMtx(uint32_t m0, uint32_t m1, uint32_t m2)
    {
        if (offMtx == 0xFFFF) return;
        uint32_t* d = reinterpret_cast<uint32_t*>(cur + offMtx);
        d[0] = m0;
        d[1] = m1;
        d[2] = m2;
    }
    void WritePos(const float* p)
    {
        if (offPos == 0xFFFF) return;
        std::memcpy(cur + offPos, p, 12);
    }
    void WriteNrm(const float* p)
    {
        if (offNrm == 0xFFFF) return;
        std::memcpy(cur + offNrm, p, 12);
    }
    void WriteBin(const float* p)
    {
        if (offBin == 0xFFFF) return;
        std::memcpy(cur + offBin, p, 12);
    }
    void WriteTan(const float* p)
    {
        if (offTan == 0xFFFF) return;
        std::memcpy(cur + offTan, p, 12);
    }
    void WriteCol(int c, uint32_t rgba)
    {
        const uint16_t off = c ? offCol1 : offCol0;
        if (off == 0xFFFF) return;
        std::memcpy(cur + off, &rgba, 4);
    }
    void WriteTex(int t, const float* uv)
    {
        if (t < 0 || t >= 8 || offTex[t] == 0xFFFF) return;
        std::memcpy(cur + offTex[t], uv, 8);
    }
};

template <typename Sink>
static void DecodeInto(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count, Sink& sink,
                       std::vector<uint8_t>& skip)
{
    const VertexLayout& l = in.layout;
    const uint8_t* defMtx = in.defaultMtx;
    Array arr[12];
    for (int i = 0; i < 12; i++)
    {
        // Resolve PhysPtr from sealed guest EA; do not re-read CP_ARRAY_*.
        arr[i].base = PhysPtr(in.arrayBaseEa[i]);
        arr[i].stride = in.arrayStride[i];
    }
    const float posScale = (l.posFmt < 4) ? 1.0f / (float)(1u << l.posShift) : 1.0f;
    const float nrmScale = (l.nrmFmt <= 1) ? 1.0f / 64.0f : (l.nrmFmt < 4 ? 1.0f / 16384.0f : 1.0f);
    const uint32_t posN = l.posCnt ? 3 : 2;
    const uint32_t posSize = kCompSize[l.posFmt] * posN;
    const uint32_t nrmCompSize = kCompSize[l.nrmFmt];
    const CompReader posRead = GetReader(l.posFmt, posN);
    const CompReader nrmRead = GetReader(l.nrmFmt, 3);
    bool anySkip = false;
    CompReader texRead[8];
    float texScale[8];
    uint32_t texN[8], texSize[8];
    int numTex = 0;
    int texSlot[8];
    for (int t = 0; t < 8; t++)
    {
        if (!l.tex[t]) continue;
        texSlot[numTex++] = t;
        texN[t] = l.texCnt[t] ? 2 : 1;
        texRead[t] = GetReader(l.texFmt[t], texN[t]);
        texScale[t] = (l.texFmt[t] < 4) ? 1.0f / (float)(1u << l.texShift[t]) : 1.0f;
        texSize[t] = kCompSize[l.texFmt[t]] * texN[t];
    }
    const bool anyTexMtx = l.texMtxIdx[0] | l.texMtxIdx[1] | l.texMtxIdx[2] | l.texMtxIdx[3] |
                           l.texMtxIdx[4] | l.texMtxIdx[5] | l.texMtxIdx[6] | l.texMtxIdx[7];
    const bool posIndexed = l.pos >= 2;
    if (posIndexed) skip.assign(count, 0);
    else skip.clear();
    const uint32_t defMtx0 = defMtx[0] | (defMtx[1] << 8) | (defMtx[2] << 16) | (defMtx[3] << 24);
    const uint32_t defMtx1 = defMtx[4] | (defMtx[5] << 8) | (defMtx[6] << 16) | (defMtx[7] << 24);

    const uint8_t* s = src;
    for (uint32_t v = 0; v < count; v++)
    {
        sink.Begin(v);
        if (l.posMtxIdx || anyTexMtx)
        {
            uint8_t mtx[9];
            memcpy(mtx, defMtx, 9);
            if (l.posMtxIdx) mtx[0] = *s++ & 63;
            for (int i = 0; i < 8; i++)
                if (l.texMtxIdx[i]) mtx[1 + i] = *s++ & 63;
            sink.WriteMtx(mtx[0] | (mtx[1] << 8) | (mtx[2] << 16) | (mtx[3] << 24),
                          mtx[4] | (mtx[5] << 8) | (mtx[6] << 16) | (mtx[7] << 24), mtx[8]);
        }
        else
            sink.WriteMtx(defMtx0, defMtx1, defMtx[8]);

        bool nullIdx = false;
        if (l.pos)
        {
            const uint8_t* p = Fetch(l.pos, s, arr[0], posSize, &nullIdx);
            float pos[3];
            posRead(p, pos, posScale);
            if (posN == 2) pos[2] = 0.0f;
            sink.WritePos(pos);
            if (nullIdx && posIndexed)
            {
                skip[v] = 1;
                anySkip = true;
            }
        }

        if (l.nrm)
        {
            float nrm[3], bin[3], tan[3];
            if (l.nrm == 1)
            {
                const uint8_t* p = s;
                s += nrmCompSize * (l.nrmCnt ? 9 : 3);
                nrmRead(p, nrm, nrmScale);
                sink.WriteNrm(nrm);
                if (l.nrmCnt)
                {
                    nrmRead(p + 3 * nrmCompSize, bin, nrmScale);
                    nrmRead(p + 6 * nrmCompSize, tan, nrmScale);
                    sink.WriteBin(bin);
                    sink.WriteTan(tan);
                }
            }
            else
            {
                auto idx = [&]() -> uint32_t {
                    if (l.nrm == 2) return *s++;
                    uint32_t x = BE16(s);
                    s += 2;
                    return x;
                };
                if (l.nrmCnt && l.nrmIndex3)
                {
                    uint32_t i0 = idx(), i1 = idx(), i2 = idx();
                    // Each index selects its own 3-component vector. The extra
                    // component offset belongs to the single-index NBT path below.
                    const uint32_t nrmBytes = nrmCompSize * 3u;
                    nrmRead(IndexedAt(arr[1].base, i0, arr[1].stride, nrmBytes), nrm, nrmScale);
                    nrmRead(IndexedAt(arr[1].base, i1, arr[1].stride, nrmBytes), bin, nrmScale);
                    nrmRead(IndexedAt(arr[1].base, i2, arr[1].stride, nrmBytes), tan, nrmScale);
                    sink.WriteNrm(nrm);
                    sink.WriteBin(bin);
                    sink.WriteTan(tan);
                }
                else
                {
                    const uint32_t nrmSpan = nrmCompSize * (l.nrmCnt ? 9u : 3u);
                    const uint8_t* p = IndexedAt(arr[1].base, idx(), arr[1].stride, nrmSpan);
                    nrmRead(p, nrm, nrmScale);
                    sink.WriteNrm(nrm);
                    if (l.nrmCnt)
                    {
                        nrmRead(p + 3 * nrmCompSize, bin, nrmScale);
                        nrmRead(p + 6 * nrmCompSize, tan, nrmScale);
                        sink.WriteBin(bin);
                        sink.WriteTan(tan);
                    }
                }
            }
        }

        for (int c = 0; c < 2; c++)
        {
            if (l.col[c])
            {
                bool dummy;
                const uint8_t* p = Fetch(l.col[c], s, arr[2 + c], kColorSize[l.colFmt[c]], &dummy);
                sink.WriteCol(c, ReadColor(p, l.colFmt[c]));
            }
            else
                sink.WriteCol(c, 0xFFFFFFFFu);
        }

        for (int k = 0; k < numTex; k++)
        {
            int t = texSlot[k];
            bool dummy;
            const uint8_t* p = Fetch(l.tex[t], s, arr[4 + t], texSize[t], &dummy);
            float uv[2];
            texRead[t](p, uv, texScale[t]);
            if (texN[t] == 1) uv[1] = 0.0f;
            sink.WriteTex(t, uv);
        }
    }
    if (posIndexed && !anySkip) skip.clear();
}

void VertexLoader_CaptureInputSnapshot(int vat, const VertexLayout& layout,
                                       NativeVertex::InputSnapshot& out)
{
    uint32_t bases[12];
    uint32_t strides[12];
    for (int i = 0; i < 12; i++)
    {
        bases[i] = g_gx.cp[CP_ARRAY_BASE + i];
        strides[i] = g_gx.cp[CP_ARRAY_STRIDE + i];
    }
    // A94: default mtx indices from NativeTransform regs (sealed into InputSnapshot).
    NativeVertex::CaptureInputSnapshotFromParts(vat, layout, bases, strides, NativeTransform::Reg(XF_MATINDEX_A),
                                                NativeTransform::Reg(XF_MATINDEX_B), out);
}

static bool HostDecodeFastEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_D3D11_HOST_DECODE_FAST");
        // Mixed formats miss the s16/f32 loops and were taking the function-pointer
        // decoder. That is the Aquarium Park replay gap (about 13 ms vs 7 ms).
        s = (e && e[0] == '0') ? 0 : 1;
    }
    return s != 0;
}

static void ReadCompsFast(uint32_t fmt, uint32_t n, const uint8_t* p, float* out, float scale)
{
    for (uint32_t i = 0; i < n; i++)
    {
        switch (fmt)
        {
        case 0: out[i] = (float)p[i] * scale; break;
        case 1: out[i] = (float)(int8_t)p[i] * scale; break;
        case 2: out[i] = (float)BE16(p + 2 * i) * scale; break;
        case 3: out[i] = (float)(int16_t)BE16(p + 2 * i) * scale; break;
        default: out[i] = BEF(p + 4 * i); break;
        }
    }
}

static bool HostDecodeFastOk(const VertexLayout& l)
{
    auto typeOk = [](uint8_t t) { return t <= 3; };
    if (!typeOk(l.pos) || (l.pos && l.posFmt > 4)) return false;
    if (!typeOk(l.nrm) || l.nrmCnt || (l.nrm && l.nrmFmt > 4)) return false;
    for (int i = 0; i < 2; i++)
        if (!typeOk(l.col[i]) || (l.col[i] && l.colFmt[i] > 5)) return false;
    for (int i = 0; i < 8; i++)
        if (!typeOk(l.tex[i]) || (l.tex[i] && l.texFmt[i] > 4)) return false;
    return true;
}

bool VertexLoader_DecodeHostFast(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                                 HostVertex* out, std::vector<uint8_t>& skip)
{
    const VertexLayout& l = in.layout;
    if (!HostDecodeFastOk(l) || (count && (!src || !out))) return false;

    const uint8_t* defMtx = in.defaultMtx;
    Array arr[12];
    for (int i = 0; i < 12; i++)
    {
        arr[i].base = PhysPtr(in.arrayBaseEa[i]);
        arr[i].stride = in.arrayStride[i];
    }
    const float posScale = (l.posFmt < 4) ? 1.0f / (float)(1u << l.posShift) : 1.0f;
    const float nrmScale = (l.nrmFmt <= 1) ? 1.0f / 64.0f : (l.nrmFmt < 4 ? 1.0f / 16384.0f : 1.0f);
    const uint32_t posN = l.posCnt ? 3u : 2u;
    const uint32_t posSize = kCompSize[l.posFmt] * posN;
    const uint32_t nrmSize = kCompSize[l.nrmFmt] * 3u;
    bool anySkip = false;
    float texScale[8];
    uint32_t texN[8], texSize[8];
    int numTex = 0;
    int texSlot[8];
    for (int t = 0; t < 8; t++)
    {
        if (!l.tex[t]) continue;
        texSlot[numTex++] = t;
        texN[t] = l.texCnt[t] ? 2u : 1u;
        texScale[t] = (l.texFmt[t] < 4) ? 1.0f / (float)(1u << l.texShift[t]) : 1.0f;
        texSize[t] = kCompSize[l.texFmt[t]] * texN[t];
    }
    const bool anyTexMtx = l.texMtxIdx[0] | l.texMtxIdx[1] | l.texMtxIdx[2] | l.texMtxIdx[3] |
                           l.texMtxIdx[4] | l.texMtxIdx[5] | l.texMtxIdx[6] | l.texMtxIdx[7];
    const bool posIndexed = l.pos >= 2;
    if (posIndexed) skip.assign(count, 0);
    else skip.clear();
    const uint32_t defMtx0 = defMtx[0] | (defMtx[1] << 8) | (defMtx[2] << 16) | (defMtx[3] << 24);
    const uint32_t defMtx1 = defMtx[4] | (defMtx[5] << 8) | (defMtx[6] << 16) | (defMtx[7] << 24);

    const uint8_t* s = src;
    for (uint32_t v = 0; v < count; v++)
    {
        HostVertex& cur = out[v];
        if (l.posMtxIdx || anyTexMtx)
        {
            uint8_t mtx[9];
            memcpy(mtx, defMtx, 9);
            if (l.posMtxIdx) mtx[0] = *s++ & 63;
            for (int i = 0; i < 8; i++)
                if (l.texMtxIdx[i]) mtx[1 + i] = *s++ & 63;
            cur.mtx[0] = mtx[0] | (mtx[1] << 8) | (mtx[2] << 16) | (mtx[3] << 24);
            cur.mtx[1] = mtx[4] | (mtx[5] << 8) | (mtx[6] << 16) | (mtx[7] << 24);
            cur.mtx[2] = mtx[8];
        }
        else
        {
            cur.mtx[0] = defMtx0;
            cur.mtx[1] = defMtx1;
            cur.mtx[2] = defMtx[8];
        }

        bool nullIdx = false;
        if (l.pos)
        {
            const uint8_t* p = Fetch(l.pos, s, arr[0], posSize, &nullIdx);
            float pos[3];
            ReadCompsFast(l.posFmt, posN, p, pos, posScale);
            if (posN == 2) pos[2] = 0.0f;
            cur.pos[0] = pos[0];
            cur.pos[1] = pos[1];
            cur.pos[2] = pos[2];
            if (nullIdx && posIndexed)
            {
                skip[v] = 1;
                anySkip = true;
            }
        }

        if (l.nrm)
        {
            float nrm[3];
            if (l.nrm == 1)
            {
                const uint8_t* p = s;
                s += nrmSize;
                ReadCompsFast(l.nrmFmt, 3, p, nrm, nrmScale);
            }
            else
            {
                uint32_t idx;
                if (l.nrm == 2) idx = *s++;
                else
                {
                    idx = BE16(s);
                    s += 2;
                }
                ReadCompsFast(l.nrmFmt, 3, IndexedAt(arr[1].base, idx, arr[1].stride, nrmSize), nrm, nrmScale);
            }
            cur.nrm[0] = nrm[0];
            cur.nrm[1] = nrm[1];
            cur.nrm[2] = nrm[2];
        }

        for (int c = 0; c < 2; c++)
        {
            if (l.col[c])
            {
                bool dummy = false;
                const uint8_t* p = Fetch(l.col[c], s, arr[2 + c], kColorSize[l.colFmt[c]], &dummy);
                cur.col[c] = ReadColor(p, l.colFmt[c]);
            }
            else
                cur.col[c] = 0xFFFFFFFFu;
        }

        for (int k = 0; k < numTex; k++)
        {
            int t = texSlot[k];
            bool dummy = false;
            const uint8_t* p = Fetch(l.tex[t], s, arr[4 + t], texSize[t], &dummy);
            float uv[2];
            ReadCompsFast(l.texFmt[t], texN[t], p, uv, texScale[t]);
            if (texN[t] == 1) uv[1] = 0.0f;
            cur.tex[t][0] = uv[0];
            cur.tex[t][1] = uv[1];
        }
    }
    if (posIndexed && !anySkip) skip.clear();
    return true;
}

static inline void LoadS16(const uint8_t* p, float* o, uint32_t n, float scale)
{
    for (uint32_t i = 0; i < n; i++)
        o[i] = (float)(int16_t)BE16(p + 2 * i) * scale;
}

// Monomorphic s16 path. The generic decoder calls ReadComps through a function
// pointer per attribute; Tropical Resort's positions, normals, and UVs are s16.
static bool VertexLoader_DecodeHostS16(const NativeVertex::InputSnapshot& in, const uint8_t* src,
                                       uint32_t count, HostVertex* out, std::vector<uint8_t>& skip)
{
    const VertexLayout& l = in.layout;
    if (!l.pos || l.posFmt != 3 || l.nrmCnt) return false;
    if (l.nrm && l.nrmFmt != 3) return false;
    for (int t = 0; t < 8; t++)
        if (l.tex[t] && l.texFmt[t] != 3) return false;
    if (count && (!src || !out)) return false;

    const uint8_t* defMtx = in.defaultMtx;
    Array arr[12];
    for (int i = 0; i < 12; i++)
    {
        arr[i].base = PhysPtr(in.arrayBaseEa[i]);
        arr[i].stride = in.arrayStride[i];
    }
    const float posScale = 1.0f / (float)(1u << l.posShift);
    const float nrmScale = 1.0f / 16384.0f;
    const uint32_t posN = l.posCnt ? 3u : 2u;
    const uint32_t posSize = 2u * posN;
    float texScale[8];
    uint32_t texN[8], texSize[8];
    int numTex = 0;
    int texSlot[8];
    for (int t = 0; t < 8; t++)
    {
        if (!l.tex[t]) continue;
        texSlot[numTex++] = t;
        texN[t] = l.texCnt[t] ? 2u : 1u;
        texScale[t] = 1.0f / (float)(1u << l.texShift[t]);
        texSize[t] = 2u * texN[t];
    }
    const bool anyTexMtx = l.texMtxIdx[0] | l.texMtxIdx[1] | l.texMtxIdx[2] | l.texMtxIdx[3] |
                           l.texMtxIdx[4] | l.texMtxIdx[5] | l.texMtxIdx[6] | l.texMtxIdx[7];
    const bool posIndexed = l.pos >= 2;
    if (posIndexed) skip.assign(count, 0);
    else skip.clear();
    bool anySkip = false;
    const uint32_t defMtx0 = defMtx[0] | (defMtx[1] << 8) | (defMtx[2] << 16) | (defMtx[3] << 24);
    const uint32_t defMtx1 = defMtx[4] | (defMtx[5] << 8) | (defMtx[6] << 16) | (defMtx[7] << 24);
    const uint8_t* s = src;
    for (uint32_t v = 0; v < count; v++)
    {
        HostVertex& cur = out[v];
        if (l.posMtxIdx || anyTexMtx)
        {
            uint8_t mtx[9];
            memcpy(mtx, defMtx, 9);
            if (l.posMtxIdx) mtx[0] = *s++ & 63;
            for (int i = 0; i < 8; i++)
                if (l.texMtxIdx[i]) mtx[1 + i] = *s++ & 63;
            cur.mtx[0] = mtx[0] | (mtx[1] << 8) | (mtx[2] << 16) | (mtx[3] << 24);
            cur.mtx[1] = mtx[4] | (mtx[5] << 8) | (mtx[6] << 16) | (mtx[7] << 24);
            cur.mtx[2] = mtx[8];
        }
        else
        {
            cur.mtx[0] = defMtx0;
            cur.mtx[1] = defMtx1;
            cur.mtx[2] = defMtx[8];
        }
        bool nullIdx = false;
        const uint8_t* pp = Fetch(l.pos, s, arr[0], posSize, &nullIdx);
        float pos[3];
        LoadS16(pp, pos, posN, posScale);
        if (posN == 2) pos[2] = 0.0f;
        cur.pos[0] = pos[0];
        cur.pos[1] = pos[1];
        cur.pos[2] = pos[2];
        if (nullIdx && posIndexed)
        {
            skip[v] = 1;
            anySkip = true;
        }
        if (l.nrm)
        {
            float nrm[3];
            if (l.nrm == 1)
            {
                LoadS16(s, nrm, 3, nrmScale);
                s += 6;
            }
            else
            {
            uint32_t idx;
            if (l.nrm == 2) idx = *s++;
            else
            {
                idx = BE16(s);
                s += 2;
            }
            LoadS16(IndexedAt(arr[1].base, idx, arr[1].stride, 6), nrm, 3, nrmScale);
            }
            cur.nrm[0] = nrm[0];
            cur.nrm[1] = nrm[1];
            cur.nrm[2] = nrm[2];
        }
        for (int c = 0; c < 2; c++)
        {
            if (l.col[c])
            {
                bool dummy = false;
                const uint8_t* pc = Fetch(l.col[c], s, arr[2 + c], kColorSize[l.colFmt[c]], &dummy);
                cur.col[c] = ReadColor(pc, l.colFmt[c]);
            }
            else
                cur.col[c] = 0xFFFFFFFFu;
        }
        for (int k = 0; k < numTex; k++)
        {
            const int t = texSlot[k];
            bool dummy = false;
            const uint8_t* pt = Fetch(l.tex[t], s, arr[4 + t], texSize[t], &dummy);
            float uv[2];
            LoadS16(pt, uv, texN[t], texScale[t]);
            if (texN[t] == 1) uv[1] = 0.0f;
            cur.tex[t][0] = uv[0];
            cur.tex[t][1] = uv[1];
        }
    }
    if (posIndexed && !anySkip) skip.clear();
    return true;
}

static inline void LoadF32(const uint8_t* p, float* o, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        o[i] = BEF(p + 4 * i);
}

// Skinned meshes are often f32. The generic path calls a reader through a
// function pointer per attribute; Aquarium Park re-decodes those lists every frame.
static bool VertexLoader_DecodeHostF32(const NativeVertex::InputSnapshot& in, const uint8_t* src,
                                       uint32_t count, HostVertex* out, std::vector<uint8_t>& skip)
{
    const VertexLayout& l = in.layout;
    if (!l.pos || l.posFmt != 4 || l.nrmCnt) return false;
    if (l.nrm && l.nrmFmt != 4) return false;
    for (int t = 0; t < 8; t++)
        if (l.tex[t] && l.texFmt[t] != 4) return false;
    if (count && (!src || !out)) return false;

    const uint8_t* defMtx = in.defaultMtx;
    Array arr[12];
    for (int i = 0; i < 12; i++)
    {
        arr[i].base = PhysPtr(in.arrayBaseEa[i]);
        arr[i].stride = in.arrayStride[i];
    }
    const uint32_t posN = l.posCnt ? 3u : 2u;
    const uint32_t posSize = 4u * posN;
    uint32_t texN[8];
    uint32_t texSize[8];
    int numTex = 0;
    int texSlot[8];
    for (int t = 0; t < 8; t++)
    {
        if (!l.tex[t]) continue;
        texSlot[numTex++] = t;
        texN[t] = l.texCnt[t] ? 2u : 1u;
        texSize[t] = 4u * (uint32_t)texN[t];
    }
    const bool anyTexMtx = l.texMtxIdx[0] | l.texMtxIdx[1] | l.texMtxIdx[2] | l.texMtxIdx[3] |
                           l.texMtxIdx[4] | l.texMtxIdx[5] | l.texMtxIdx[6] | l.texMtxIdx[7];
    const bool posIndexed = l.pos >= 2;
    if (posIndexed) skip.assign(count, 0);
    else skip.clear();
    bool anySkip = false;
    const uint32_t defMtx0 = defMtx[0] | (defMtx[1] << 8) | (defMtx[2] << 16) | (defMtx[3] << 24);
    const uint32_t defMtx1 = defMtx[4] | (defMtx[5] << 8) | (defMtx[6] << 16) | (defMtx[7] << 24);
    const uint8_t* s = src;
    for (uint32_t v = 0; v < count; v++)
    {
        HostVertex& cur = out[v];
        if (l.posMtxIdx || anyTexMtx)
        {
            uint8_t mtx[9];
            memcpy(mtx, defMtx, 9);
            if (l.posMtxIdx) mtx[0] = *s++ & 63;
            for (int i = 0; i < 8; i++)
                if (l.texMtxIdx[i]) mtx[1 + i] = *s++ & 63;
            cur.mtx[0] = mtx[0] | (mtx[1] << 8) | (mtx[2] << 16) | (mtx[3] << 24);
            cur.mtx[1] = mtx[4] | (mtx[5] << 8) | (mtx[6] << 16) | (mtx[7] << 24);
            cur.mtx[2] = mtx[8];
        }
        else
        {
            cur.mtx[0] = defMtx0;
            cur.mtx[1] = defMtx1;
            cur.mtx[2] = defMtx[8];
        }
        bool nullIdx = false;
        const uint8_t* pp = Fetch(l.pos, s, arr[0], posSize, &nullIdx);
        float pos[3];
        LoadF32(pp, pos, posN);
        if (posN == 2) pos[2] = 0.0f;
        cur.pos[0] = pos[0];
        cur.pos[1] = pos[1];
        cur.pos[2] = pos[2];
        if (nullIdx && posIndexed)
        {
            skip[v] = 1;
            anySkip = true;
        }
        if (l.nrm)
        {
            float nrm[3];
            if (l.nrm == 1)
            {
                LoadF32(s, nrm, 3);
                s += 12;
            }
            else
            {
                uint32_t idx;
                if (l.nrm == 2) idx = *s++;
                else
                {
                    idx = BE16(s);
                    s += 2;
                }
                LoadF32(IndexedAt(arr[1].base, idx, arr[1].stride, 12), nrm, 3);
            }
            cur.nrm[0] = nrm[0];
            cur.nrm[1] = nrm[1];
            cur.nrm[2] = nrm[2];
        }
        for (int c = 0; c < 2; c++)
        {
            if (l.col[c])
            {
                bool dummy = false;
                const uint8_t* pc = Fetch(l.col[c], s, arr[2 + c], kColorSize[l.colFmt[c]], &dummy);
                cur.col[c] = ReadColor(pc, l.colFmt[c]);
            }
            else
                cur.col[c] = 0xFFFFFFFFu;
        }
        for (int k = 0; k < numTex; k++)
        {
            const int t = texSlot[k];
            bool dummy = false;
            const uint8_t* pt = Fetch(l.tex[t], s, arr[4 + t], texSize[t], &dummy);
            float uv[2];
            LoadF32(pt, uv, texN[t]);
            if (texN[t] == 1) uv[1] = 0.0f;
            cur.tex[t][0] = uv[0];
            cur.tex[t][1] = uv[1];
        }
    }
    if (posIndexed && !anySkip) skip.clear();
    return true;
}

void VertexLoader_DecodeHostSlow(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                                 HostVertex* out, std::vector<uint8_t>& skip)
{
    HostSink sink;
    sink.out = out;
    DecodeInto(in, src, count, sink, skip);
}

static uint64_t s_s16Verts = 0, s_slowVerts = 0;
static uint64_t s_slowK0[8], s_slowK1[8], s_slowV[8];
static uint32_t s_slowWhy[8];

static void PackSlowLayout(const VertexLayout& l, uint64_t& k0, uint64_t& k1, uint32_t& why)
{
    why = 0;
    if (!l.pos) why |= 1;
    if (l.posFmt != 3) why |= 2;
    if (l.nrmCnt) why |= 4;
    if (l.nrm && l.nrmFmt != 3) why |= 8;
    k0 = (uint64_t)l.pos | ((uint64_t)l.posFmt << 4) | ((uint64_t)l.posCnt << 7) |
         ((uint64_t)l.posMtxIdx << 8) | ((uint64_t)l.nrm << 12) | ((uint64_t)l.nrmFmt << 16) |
         ((uint64_t)l.nrmCnt << 19) | ((uint64_t)l.nrmIndex3 << 20) | ((uint64_t)l.col[0] << 24) |
         ((uint64_t)l.colFmt[0] << 28) | ((uint64_t)l.col[1] << 32) | ((uint64_t)l.colFmt[1] << 36);
    k1 = 0;
    for (int t = 0; t < 8; t++)
    {
        if (l.tex[t] && l.texFmt[t] != 3) why |= 16;
        k1 |= ((uint64_t)l.tex[t] | ((uint64_t)l.texFmt[t] << 4) | ((uint64_t)l.texCnt[t] << 7))
              << (t * 8);
    }
}

static bool LayoutProbeOn()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_VTX_LAYOUT");
        s = (e && e[0] == '1') ? 1 : 0;
    }
    return s != 0;
}

static void NoteSlowLayout(const VertexLayout& l, uint32_t count)
{
    uint64_t k0, k1;
    uint32_t why;
    PackSlowLayout(l, k0, k1, why);
    s_slowVerts += count;
    for (int i = 0; i < 8; i++)
    {
        if (s_slowV[i] && s_slowK0[i] == k0 && s_slowK1[i] == k1)
        {
            s_slowV[i] += count;
            return;
        }
    }
    for (int i = 0; i < 8; i++)
    {
        if (!s_slowV[i])
        {
            s_slowK0[i] = k0;
            s_slowK1[i] = k1;
            s_slowWhy[i] = why;
            s_slowV[i] = count;
            return;
        }
    }
}

void VertexLoader_SlowLayoutTake(uint64_t& s16Verts, uint64_t& slowVerts, uint64_t key0[3], uint64_t key1[3],
                                 uint32_t why[3], uint64_t verts[3])
{
    s16Verts = s_s16Verts;
    slowVerts = s_slowVerts;
    s_s16Verts = s_slowVerts = 0;
    int slot[3] = {-1, -1, -1};
    for (int i = 0; i < 8; i++)
    {
        if (!s_slowV[i]) continue;
        int place = 2;
        if (slot[0] < 0 || s_slowV[i] > s_slowV[slot[0]]) place = 0;
        else if (slot[1] < 0 || s_slowV[i] > s_slowV[slot[1]]) place = 1;
        else if (slot[2] < 0 || s_slowV[i] > s_slowV[slot[2]]) place = 2;
        else continue;
        for (int j = 2; j > place; j--) slot[j] = slot[j - 1];
        slot[place] = i;
    }
    for (int k = 0; k < 3; k++)
    {
        if (slot[k] < 0)
        {
            key0[k] = key1[k] = verts[k] = 0;
            why[k] = 0;
            continue;
        }
        const int i = slot[k];
        key0[k] = s_slowK0[i];
        key1[k] = s_slowK1[i];
        why[k] = s_slowWhy[i];
        verts[k] = s_slowV[i];
        s_slowV[i] = 0;
    }
    for (int i = 0; i < 8; i++) s_slowV[i] = 0;
}

void VertexLoader_Decode(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                         HostVertex* out, std::vector<uint8_t>& skip)
{
    if (HostVtxCache_TryCopy(in, src, count, out, skip)) return;
    if (VertexLoader_DecodeHostS16(in, src, count, out, skip) ||
        VertexLoader_DecodeHostF32(in, src, count, out, skip) ||
        (HostDecodeFastEnabled() && VertexLoader_DecodeHostFast(in, src, count, out, skip)))
        s_s16Verts += count;
    else
    {
        if (LayoutProbeOn()) NoteSlowLayout(in.layout, count);
        else s_slowVerts += count;
        VertexLoader_DecodeHostSlow(in, src, count, out, skip);
    }
    HostVtxCache_Store(in, src, count, out, skip);
}

void VertexLoader_Decode(const VertexLayout& l, const uint8_t* src, uint32_t count, HostVertex* out,
                         std::vector<uint8_t>& skip)
{
    NativeVertex::InputSnapshot snap{};
    VertexLoader_CaptureInputSnapshot(0, l, snap);
    VertexLoader_Decode(snap, src, count, out, skip);
}

// A161/A171/A176: specialised packed path — POS (+ optional NRM/TEX0–7/colors),
// direct or indexed, any GX numeric fmt, optional posMtxIdx + texMtxIdx. No NBT.
static bool DecodePackedSimplePosNrmTex0(const NativeVertex::InputSnapshot& in, const uint8_t* src,
                                         uint32_t count, const NativeVertex::Layout& native,
                                         void* outBytes, std::vector<uint8_t>& skip)
{
    const VertexLayout& l = in.layout;
    auto typeOk = [](uint8_t t) { return t >= 1 && t <= 3; };
    if (!typeOk(l.pos) || !l.posCnt || l.posFmt > 4) return false;
    if (l.nrm)
    {
        if (!typeOk(l.nrm) || l.nrmCnt || l.nrmFmt > 4) return false;
    }
    for (int i = 0; i < 8; i++)
    {
        if (!l.tex[i]) continue;
        if (!typeOk(l.tex[i]) || !l.texCnt[i] || l.texFmt[i] > 4) return false;
    }

    uint16_t offPos = 0xFFFF, offNrm = 0xFFFF;
    uint16_t offTex[8];
    for (int i = 0; i < 8; i++)
        offTex[i] = 0xFFFF;
    uint16_t offCol0 = 0xFFFF, offCol1 = 0xFFFF, offMtx = 0xFFFF;
    for (uint32_t i = 0; i < native.attrCount; i++)
    {
        const auto& a = native.attrs[i];
        switch (a.semantic)
        {
        case NativeVertex::Semantic::Position: offPos = a.offset; break;
        case NativeVertex::Semantic::Normal: offNrm = a.offset; break;
        case NativeVertex::Semantic::TexCoord0: offTex[0] = a.offset; break;
        case NativeVertex::Semantic::TexCoord1: offTex[1] = a.offset; break;
        case NativeVertex::Semantic::TexCoord2: offTex[2] = a.offset; break;
        case NativeVertex::Semantic::TexCoord3: offTex[3] = a.offset; break;
        case NativeVertex::Semantic::TexCoord4: offTex[4] = a.offset; break;
        case NativeVertex::Semantic::TexCoord5: offTex[5] = a.offset; break;
        case NativeVertex::Semantic::TexCoord6: offTex[6] = a.offset; break;
        case NativeVertex::Semantic::TexCoord7: offTex[7] = a.offset; break;
        case NativeVertex::Semantic::Color0: offCol0 = a.offset; break;
        case NativeVertex::Semantic::Color1: offCol1 = a.offset; break;
        case NativeVertex::Semantic::MatrixIndices: offMtx = a.offset; break;
        case NativeVertex::Semantic::Binormal:
        case NativeVertex::Semantic::Tangent: return false;
        default: break;
        }
    }
    if (offPos == 0xFFFF) return false;
    if (l.nrm && offNrm == 0xFFFF) return false;
    for (int i = 0; i < 8; i++)
        if (l.tex[i] && offTex[i] == 0xFFFF) return false;

    Array arr[12];
    for (int i = 0; i < 12; i++)
    {
        arr[i].base = PhysPtr(in.arrayBaseEa[i]);
        arr[i].stride = in.arrayStride[i];
    }
    const uint8_t* defMtx = in.defaultMtx;
    uint8_t mtxBytes[9];
    std::memcpy(mtxBytes, defMtx, 9);
    const float posScale = (l.posFmt < 4) ? 1.0f / (float)(1u << l.posShift) : 1.0f;
    const float nrmScale = (l.nrmFmt <= 1) ? 1.0f / 64.0f : (l.nrmFmt < 4 ? 1.0f / 16384.0f : 1.0f);
    float texScale[8]{};
    CompReader texRead[8]{};
    uint32_t texSize[8]{};
    for (int i = 0; i < 8; i++)
    {
        if (!l.tex[i]) continue;
        texScale[i] = (l.texFmt[i] < 4) ? 1.0f / (float)(1u << l.texShift[i]) : 1.0f;
        texRead[i] = GetReader(l.texFmt[i], 2);
        texSize[i] = kCompSize[l.texFmt[i]] * 2u;
    }
    const CompReader posRead = GetReader(l.posFmt, 3);
    const CompReader nrmRead = l.nrm ? GetReader(l.nrmFmt, 3) : nullptr;
    const uint32_t posSize = kCompSize[l.posFmt] * 3u;
    const uint32_t nrmSize = l.nrm ? kCompSize[l.nrmFmt] * 3u : 0;
    const uint32_t colDirect0 = l.col[0] ? kColorSize[l.colFmt[0]] : 0;
    const uint32_t colDirect1 = l.col[1] ? kColorSize[l.colFmt[1]] : 0;
    const bool posIndexed = l.pos >= 2;

    if (posIndexed) skip.assign(count, 0);
    else skip.clear();
    bool anySkip = false;

    uint8_t* base = static_cast<uint8_t*>(outBytes);
    const uint32_t stride = native.stride;
    const uint8_t* s = src;
    const bool anyTexMtx = l.texMtxIdx[0] | l.texMtxIdx[1] | l.texMtxIdx[2] | l.texMtxIdx[3] |
                           l.texMtxIdx[4] | l.texMtxIdx[5] | l.texMtxIdx[6] | l.texMtxIdx[7];
    for (uint32_t v = 0; v < count; v++)
    {
        uint8_t* cur = base + (size_t)v * stride;
        if (l.posMtxIdx || anyTexMtx)
            std::memcpy(mtxBytes, defMtx, 9);
        if (l.posMtxIdx)
            mtxBytes[0] = *s++ & 63;
        // A176: per-vertex tex matrix indices (same order as DecodeInto).
        if (anyTexMtx)
        {
            for (int i = 0; i < 8; i++)
            {
                if (l.texMtxIdx[i])
                    mtxBytes[1 + i] = *s++ & 63;
            }
        }
        if (offMtx != 0xFFFF)
        {
            uint32_t* d = reinterpret_cast<uint32_t*>(cur + offMtx);
            d[0] = mtxBytes[0] | (mtxBytes[1] << 8) | (mtxBytes[2] << 16) | (mtxBytes[3] << 24);
            d[1] = mtxBytes[4] | (mtxBytes[5] << 8) | (mtxBytes[6] << 16) | (mtxBytes[7] << 24);
            d[2] = mtxBytes[8];
        }

        {
            bool nullIdx = false;
            const uint8_t* p = Fetch(l.pos, s, arr[0], posSize, &nullIdx);
            float pos[3];
            posRead(p, pos, posScale);
            std::memcpy(cur + offPos, pos, 12);
            if (nullIdx && posIndexed)
            {
                skip[v] = 1;
                anySkip = true;
            }
        }

        if (l.nrm)
        {
            bool dummy = false;
            const uint8_t* p = Fetch(l.nrm, s, arr[1], nrmSize, &dummy);
            float nrm[3];
            nrmRead(p, nrm, nrmScale);
            std::memcpy(cur + offNrm, nrm, 12);
        }

        for (int c = 0; c < 2; c++)
        {
            const uint16_t off = c ? offCol1 : offCol0;
            if (off == 0xFFFF) continue;
            uint32_t rgba = 0xFFFFFFFFu;
            if (l.col[c])
            {
                bool dummy = false;
                const uint8_t* p =
                    Fetch(l.col[c], s, arr[2 + c], c ? colDirect1 : colDirect0, &dummy);
                rgba = ReadColor(p, l.colFmt[c]);
            }
            std::memcpy(cur + off, &rgba, 4);
        }

        for (int ti = 0; ti < 8; ti++)
        {
            if (!l.tex[ti]) continue;
            bool dummy = false;
            const uint8_t* p = Fetch(l.tex[ti], s, arr[4 + ti], texSize[ti], &dummy);
            float uv[2];
            texRead[ti](p, uv, texScale[ti]);
            std::memcpy(cur + offTex[ti], uv, 8);
        }
    }
    GfxNative_NoteA161DecodeFast(count);
    if (posIndexed && !anySkip) skip.clear();
    return true;
}

bool VertexLoader_DecodePacked(const NativeVertex::InputSnapshot& in, const uint8_t* src, uint32_t count,
                               const NativeVertex::Layout& native, void* outBytes,
                               std::vector<uint8_t>& skip)
{
    if (!outBytes || native.stride == 0 || native.attrCount == 0 || native.schemaVersion != 2)
        return false;
    if (count)
    {
        const uint64_t total = (uint64_t)native.stride * (uint64_t)count;
        if (total / native.stride != count) return false;
    }
    const bool a161 = GfxNative_DecodeOptEnabled();
    if (a161 && DecodePackedSimplePosNrmTex0(in, src, count, native, outBytes, skip))
        return true;
    if (a161) GfxNative_NoteA161DecodeSlow(count);
    PackedSink sink(native, outBytes, a161);
    DecodeInto(in, src, count, sink, skip);
    return true;
}

bool VertexLoader_DecodePacked(const VertexLayout& l, const uint8_t* src, uint32_t count,
                               const NativeVertex::Layout& native, void* outBytes,
                               std::vector<uint8_t>& skip)
{
    NativeVertex::InputSnapshot snap{};
    VertexLoader_CaptureInputSnapshot(0, l, snap);
    return VertexLoader_DecodePacked(snap, src, count, native, outBytes, skip);
}
