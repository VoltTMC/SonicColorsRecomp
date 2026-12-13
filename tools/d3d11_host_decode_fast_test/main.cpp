// Specialised HostVertex decode must match DecodeInto bytes and skip flags.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x20000];
uint8_t* g_base = nullptr;

bool GfxNative_DecodeOptEnabled() { return true; }
void GfxNative_NoteA161DecodeFast(uint32_t) {}
void GfxNative_NoteA161DecodeSlow(uint32_t) {}

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static void WriteBE16(uint8_t* p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void WriteBE32(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void WriteBEF(uint8_t* p, float f)
{
    uint32_t u;
    std::memcpy(&u, &f, 4);
    WriteBE32(p, u);
}

static NativeVertex::InputSnapshot MakeSnap(const VertexLayout& l)
{
    NativeVertex::InputSnapshot s{};
    s.schemaVersion = 1;
    s.sealed = 1;
    s.layout = l;
    for (int i = 0; i < 9; i++) s.defaultMtx[i] = (uint8_t)(i + 1);
    return s;
}

static bool Same(const std::vector<HostVertex>& a, const std::vector<HostVertex>& b,
                 const std::vector<uint8_t>& sa, const std::vector<uint8_t>& sb)
{
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(HostVertex)) == 0 && sa == sb;
}

static void Compare(const char* name, const NativeVertex::InputSnapshot& snap, const uint8_t* src, uint32_t count,
                    bool expectFast)
{
    std::vector<HostVertex> slow(count ? count : 1), fast(count ? count : 1);
    std::memset(slow.data(), 0xA5, slow.size() * sizeof(HostVertex));
    std::memset(fast.data(), 0xA5, fast.size() * sizeof(HostVertex));
    std::vector<uint8_t> skipSlow, skipFast;
    VertexLoader_DecodeHostSlow(snap, src, count, slow.data(), skipSlow);
    const bool used = VertexLoader_DecodeHostFast(snap, src, count, fast.data(), skipFast);
    if (expectFast)
    {
        Expect(used, name);
        Expect(Same(slow, fast, skipSlow, skipFast), name);
    }
    else
        Expect(!used, name);
}

int main()
{
    g_base = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(g_mem1) - 0x80000000ull);
    std::memset(g_mem1, 0, sizeof(g_mem1));

    // Direct float position, normal, RGBA8, two-component UV, matrix index.
    {
        VertexLayout l{};
        l.posMtxIdx = 1;
        l.pos = 1;
        l.posCnt = 1;
        l.posFmt = 4;
        l.nrm = 1;
        l.nrmFmt = 4;
        l.col[0] = 1;
        l.colFmt[0] = 5;
        l.tex[0] = 1;
        l.texCnt[0] = 1;
        l.texFmt[0] = 4;
        std::vector<uint8_t> stream;
        auto emit = [&](uint8_t mtx, float x) {
            stream.push_back(mtx);
            size_t o = stream.size();
            stream.resize(o + 12 + 12 + 4 + 8);
            WriteBEF(stream.data() + o, x);
            WriteBEF(stream.data() + o + 4, x + 1);
            WriteBEF(stream.data() + o + 8, x + 2);
            WriteBEF(stream.data() + o + 12, 0.f);
            WriteBEF(stream.data() + o + 16, 1.f);
            WriteBEF(stream.data() + o + 20, 0.f);
            stream[o + 24] = 0x11;
            stream[o + 25] = 0x22;
            stream[o + 26] = 0x33;
            stream[o + 27] = 0x44;
            WriteBEF(stream.data() + o + 28, 0.25f);
            WriteBEF(stream.data() + o + 32, 0.75f);
        };
        emit(3, 1.25f);
        emit(9, -4.f);
        Compare("direct float", MakeSnap(l), stream.data(), 2, true);
    }

    // Every numeric format, 2-component position, 1-component UV, indexed position.
    for (uint8_t fmt = 0; fmt <= 4; fmt++)
    {
        VertexLayout l{};
        l.pos = 2;
        l.posCnt = 0;
        l.posFmt = fmt;
        l.posShift = 2;
        l.nrm = 2;
        l.nrmFmt = fmt;
        l.tex[0] = 3;
        l.texCnt[0] = 0;
        l.texFmt[0] = fmt;
        l.texShift[0] = 1;
        l.tex[1] = 1;
        l.texCnt[1] = 1;
        l.texFmt[1] = fmt;
        l.texShift[1] = 3;
        l.col[0] = 2;
        l.colFmt[0] = 0;
        l.col[1] = 1;
        l.colFmt[1] = 3;
        l.texMtxIdx[0] = 1;
        l.texMtxIdx[7] = 1;

        const uint32_t comp = fmt == 4 ? 4u : (fmt >= 2 ? 2u : 1u);
        uint8_t* parr = PhysPtr(0x1000);
        uint8_t* narr = PhysPtr(0x1400);
        uint8_t* tarr = PhysPtr(0x1800);
        uint8_t* carr = PhysPtr(0x1C00);
        std::memset(parr, 0, 0x400);
        std::memset(narr, 0, 0x400);
        std::memset(tarr, 0, 0x400);
        std::memset(carr, 0, 0x400);
        for (int i = 0; i < 8; i++)
        {
            for (uint32_t c = 0; c < 3; c++)
            {
                if (fmt == 4)
                {
                    WriteBEF(parr + i * 16 + c * 4, 1.f + (float)i + (float)c);
                    WriteBEF(narr + i * 16 + c * 4, 0.1f * (float)(i + 1));
                }
                else if (fmt >= 2)
                {
                    WriteBE16(parr + i * 8 + c * 2, (uint16_t)(10 * i + (int)c));
                    WriteBE16(narr + i * 8 + c * 2, (uint16_t)(3 * i + (int)c));
                }
                else
                {
                    parr[i * 4 + c] = (uint8_t)(8 * i + (int)c);
                    narr[i * 4 + c] = (uint8_t)(5 * i + (int)c);
                }
            }
            if (fmt == 4) WriteBEF(tarr + i * 8, 0.5f * (float)i);
            else if (fmt >= 2) WriteBE16(tarr + i * 4, (uint16_t)(i + 2));
            else tarr[i * 2] = (uint8_t)(i + 2);
            WriteBE16(carr + i * 2, (uint16_t)(0x8000u | (uint32_t)i));
        }

        auto snap = MakeSnap(l);
        snap.arrayBaseEa[0] = 0x1000;
        snap.arrayStride[0] = fmt == 4 ? 16 : (fmt >= 2 ? 8 : 4);
        snap.arrayBaseEa[1] = 0x1400;
        snap.arrayStride[1] = fmt == 4 ? 16 : (fmt >= 2 ? 8 : 4);
        snap.arrayBaseEa[2] = 0x1C00;
        snap.arrayStride[2] = 2;
        snap.arrayBaseEa[4] = 0x1800;
        snap.arrayStride[4] = fmt == 4 ? 8 : (fmt >= 2 ? 4 : 2);

        std::vector<uint8_t> stream;
        auto emit = [&](uint8_t pidx) {
            stream.push_back((uint8_t)(0x40 | 5));
            stream.push_back(7);
            stream.push_back(pidx);
            stream.push_back(1); // normal index
            stream.push_back(2); // color index
            WriteBEF(stream.data() + stream.size(), 0); // placeholder replaced below
        };
        // Build vertices explicitly so the float payload size stays correct.
        stream.clear();
        for (uint8_t v = 0; v < 3; v++)
        {
            stream.push_back((uint8_t)(0x40 | (v + 1)));
            stream.push_back(7);
            stream.push_back(v == 2 ? 0xFF : v);
            stream.push_back(1);
            stream.push_back(2);
            stream.push_back(0);
            stream.push_back(v); // tex0 index, 16-bit
            const uint32_t uvBytes = comp * 2;
            size_t o = stream.size();
            stream.resize(o + uvBytes + 2);
            if (fmt == 4)
            {
                WriteBEF(stream.data() + o, 0.2f * (float)v);
                WriteBEF(stream.data() + o + 4, 0.4f * (float)v);
            }
            else if (fmt >= 2)
            {
                WriteBE16(stream.data() + o, (uint16_t)(v + 3));
                WriteBE16(stream.data() + o + 2, (uint16_t)(v + 4));
            }
            else
            {
                stream[o] = (uint8_t)(v + 3);
                stream[o + 1] = (uint8_t)(v + 4);
            }
            WriteBE16(stream.data() + o + uvBytes, 0x1234);
        }
        char name[32];
        std::snprintf(name, sizeof(name), "fmt %u indexed", fmt);
        Compare(name, snap, stream.data(), 3, true);
        (void)comp;
        (void)emit;
    }

    // Signed formats and remaining color formats.
    for (uint8_t cf = 0; cf <= 5; cf++)
    {
        VertexLayout l{};
        l.pos = 1;
        l.posCnt = 1;
        l.posFmt = 1;
        l.posShift = 1;
        l.col[0] = 1;
        l.colFmt[0] = cf;
        const uint32_t csz = cf == 0 || cf == 3 ? 2u : (cf == 1 || cf == 4 ? 3u : 4u);
        uint8_t stream[16] = { (uint8_t)-4, 8, (uint8_t)-2, 0x12, 0x34, 0x56, 0x78, 0x9A };
        Compare("signed pos and color", MakeSnap(l), stream, 1, true);
        (void)csz;
    }

    // NBT stays on DecodeInto.
    {
        VertexLayout l{};
        l.pos = 1;
        l.posCnt = 1;
        l.posFmt = 4;
        l.nrm = 1;
        l.nrmCnt = 1;
        l.nrmFmt = 4;
        uint8_t stream[12 + 36]{};
        Compare("nbt fallback", MakeSnap(l), stream, 1, false);
    }

    // No attributes still writes matrix indices and default colors.
    {
        VertexLayout l{};
        Compare("empty layout", MakeSnap(l), nullptr, 0, true);
        uint8_t unused = 0;
        Compare("empty attrs", MakeSnap(l), &unused, 1, true);
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d checks failed\n", g_fails);
        return 1;
    }
    std::printf("d3d11 host decode fast: ok\n");
    return 0;
}
