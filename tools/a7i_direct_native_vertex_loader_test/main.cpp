// A7i: GX → packed NativeVertex decode matches A7h HostVertex+pack oracle; arena direct seal.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/kernel/memory.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

GXState g_gx{};
static uint8_t g_mem1[0x20000];
uint8_t* g_base = nullptr;

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

bool VkGx_IsActive() { return false; }
bool VkGx_DrawPacket(const NativeDrawPacket&, std::string&) { return true; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error)
{
    if (cmd.kind == NativeRender::CmdKind::Draw && cmd.draw)
        return VkGx_DrawPacket(*cmd.draw, error);
    return true;
}
bool VkGx_ExecuteFrame(const NativeRender::Frame&, std::string&) { return true; }
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest&, std::string&) { return true; }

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

static const void* AttrInPacked(const NativeVertex::Layout& lay, const uint8_t* vert,
                                NativeVertex::Semantic sem)
{
    for (uint32_t i = 0; i < lay.attrCount; i++)
        if (lay.attrs[i].semantic == sem)
            return vert + lay.attrs[i].offset;
    return nullptr;
}

static VertexLayout MakeDirectPosColTex()
{
    VertexLayout l{};
    l.pos = 1;
    l.posCnt = 1;
    l.posFmt = 4;
    l.col[0] = 1;
    l.colFmt[0] = 5;
    l.tex[0] = 1;
    l.texCnt[0] = 1;
    l.texFmt[0] = 4;
    l.posMtxIdx = 1;
    l.size = 1 + 12 + 4 + 8;
    return l;
}

static void EmitVert(std::vector<uint8_t>& stream, uint8_t mtx, float x, float y, float z, uint32_t rgba,
                     float u, float v)
{
    stream.push_back(mtx);
    size_t o = stream.size();
    stream.resize(o + 12 + 4 + 8);
    WriteBEF(stream.data() + o + 0, x);
    WriteBEF(stream.data() + o + 4, y);
    WriteBEF(stream.data() + o + 8, z);
    std::memcpy(stream.data() + o + 12, &rgba, 4);
    WriteBEF(stream.data() + o + 16, u);
    WriteBEF(stream.data() + o + 20, v);
}

int main()
{
    // PhysPtr(p) = g_base + (0x80000000 | p) → g_mem1 + p for small MEM1 phys addrs.
    g_base = reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(g_mem1) - 0x80000000ull);
    std::memset(g_mem1, 0, sizeof(g_mem1));
    std::memset(&g_gx, 0, sizeof(g_gx));
    g_gx.xfregs[XF_MATINDEX_A] = 0;
    g_gx.xfregs[XF_MATINDEX_B] = 0;

    NativeVertex::ResetStats();
    NativeRender_ResetStats();

    const VertexLayout gx = MakeDirectPosColTex();
    const uint32_t mask = VertexLoader_Components(gx);
    NativeVertex::Layout lay{};
    Expect(NativeVertex::FromHostComponents(mask, lay), "layout");
    const NativeVertex::Layout* interned = NativeVertex::Intern(lay);
    Expect(interned && interned->stride > 0 && interned->stride < sizeof(HostVertex), "packed stride");

    std::vector<uint8_t> stream;
    EmitVert(stream, 3, 1.25f, -2.5f, 3.75f, 0xFF806040u, 0.25f, 0.75f);
    EmitVert(stream, 5, 9.f, 0.f, -1.f, 0x11223344u, 0.5f, 0.5f);

    std::vector<HostVertex> hv(2);
    std::vector<uint8_t> skip;
    VertexLoader_Decode(gx, stream.data(), 2, hv.data(), skip);
    std::vector<uint8_t> oracle((size_t)interned->stride * 2);
    Expect(NativeVertex::PackFromHostVertices(*interned, hv.data(), 2, oracle.data()), "oracle pack");

    std::vector<uint8_t> direct((size_t)interned->stride * 2);
    Expect(VertexLoader_DecodePacked(gx, stream.data(), 2, *interned, direct.data(), skip), "direct");
    Expect(std::memcmp(oracle.data(), direct.data(), oracle.size()) == 0, "bytes match oracle");

    const float* p0 = (const float*)AttrInPacked(*interned, direct.data(), NativeVertex::Semantic::Position);
    Expect(p0 && p0[0] == 1.25f && p0[1] == -2.5f && p0[2] == 3.75f, "pos0");
    const uint32_t* c0 =
        (const uint32_t*)AttrInPacked(*interned, direct.data(), NativeVertex::Semantic::Color0);
    Expect(c0 && *c0 == 0xFF806040u, "col0");
    const float* t0 =
        (const float*)AttrInPacked(*interned, direct.data(), NativeVertex::Semantic::TexCoord0);
    Expect(t0 && t0[0] == 0.25f && t0[1] == 0.75f, "tex0");
    const uint32_t* m0 =
        (const uint32_t*)AttrInPacked(*interned, direct.data(), NativeVertex::Semantic::MatrixIndices);
    Expect(m0 && (m0[0] & 0xFF) == 3, "mtx0");

    // Indexed position
    {
        VertexLayout ix = gx;
        ix.pos = 2;
        ix.posMtxIdx = 0;
        ix.size = 1 + 4 + 8;
        uint8_t* arr = PhysPtr(0x1000);
        WriteBEF(arr + 0, 10.f);
        WriteBEF(arr + 4, 20.f);
        WriteBEF(arr + 8, 30.f);
        g_gx.cp[CP_ARRAY_BASE + 0] = 0x1000;
        g_gx.cp[CP_ARRAY_STRIDE + 0] = 12;

        std::vector<uint8_t> istream;
        istream.push_back(0);
        size_t o = istream.size();
        istream.resize(o + 4 + 8);
        uint32_t rgba = 0xAABBCCDDu;
        std::memcpy(istream.data() + o, &rgba, 4);
        WriteBEF(istream.data() + o + 4, 0.1f);
        WriteBEF(istream.data() + o + 8, 0.2f);

        NativeVertex::Layout ilay{};
        Expect(NativeVertex::FromHostComponents(VertexLoader_Components(ix), ilay), "ix layout");
        const NativeVertex::Layout* iIntern = NativeVertex::Intern(ilay);

        HostVertex ihv{};
        VertexLoader_Decode(ix, istream.data(), 1, &ihv, skip);
        std::vector<uint8_t> iOracle(iIntern->stride), iDirect(iIntern->stride);
        Expect(NativeVertex::PackFromHostVertices(*iIntern, &ihv, 1, iOracle.data()), "ix oracle");
        Expect(VertexLoader_DecodePacked(ix, istream.data(), 1, *iIntern, iDirect.data(), skip),
               "ix direct");
        Expect(std::memcmp(iOracle.data(), iDirect.data(), iOracle.size()) == 0, "ix parity");
        const float* ip =
            (const float*)AttrInPacked(*iIntern, iDirect.data(), NativeVertex::Semantic::Position);
        Expect(ip && ip[0] == 10.f && ip[1] == 20.f && ip[2] == 30.f, "ix pos");
        WriteBEF(arr, 99.f);
        Expect(ip[0] == 10.f, "source mutation ignored");
    }

    // Mixed: direct colour + indexed pos already covered; ownership seal
    {
        NativeRender_ResetStats();
        uint8_t* dst = NativeRender_GeomAppendPacked(2, interned->stride, interned);
        Expect(dst != nullptr, "append");
        Expect(VertexLoader_DecodePacked(gx, stream.data(), 2, *interned, dst, skip), "append decode");

        uint32_t idx[3] = {0, 1, 0};
        GfxDrawBatch b{};
        b.verts = NativeRender_GeomPendingVerts();
        b.vertCount = 2;
        b.vertStride = interned->stride;
        b.nativeVertexLayout = interned;
        b.indices = idx;
        b.indexCount = 3;
        b.hasShaderKeys = true;
        b.vsKey.components = mask;
        Expect(NativeRender_SealDrawBatch(b), "seal direct");
        Expect(NativeRender_GeomIsSealed(b), "sealed");
        Expect(NativeRender_Stats().vertDirectSeals == 1, "direct seal stat");
        Expect(NativeRender_Stats().vertHostVertexBytesAvoided == 2 * sizeof(HostVertex), "avoided");
        Expect(std::memcmp(b.verts, oracle.data(), oracle.size()) == 0, "sealed bytes");

        const void* sealed = b.verts;
        std::vector<uint8_t> copy((const uint8_t*)sealed, (const uint8_t*)sealed + oracle.size());
        uint8_t* dst2 = NativeRender_GeomAppendPacked(1, interned->stride, interned);
        Expect(dst2 != nullptr, "append2");
        VertexLoader_DecodePacked(gx, stream.data(), 1, *interned, dst2, skip);
        Expect(std::memcmp(sealed, copy.data(), copy.size()) == 0, "no clobber");
        NativeRender_GeomAbandonPending();
    }

    Expect(NativeRender_GeomAppendPacked(1, 0, interned) == nullptr, "bad stride");
    Expect(VertexLoader_DecodePacked(gx, stream.data(), 1, *interned, nullptr, skip) == false, "null out");
    {
        NativeVertex::Layout bad{};
        Expect(VertexLoader_DecodePacked(gx, stream.data(), 1, bad, direct.data(), skip) == false,
               "bad layout");
    }

    // Absent colour: HostVertex defaults; packed omits attr; parity on present fields
    {
        VertexLayout posOnly{};
        posOnly.pos = 1;
        posOnly.posCnt = 1;
        posOnly.posFmt = 4;
        posOnly.size = 12;
        std::vector<uint8_t> ps(12);
        WriteBEF(ps.data() + 0, 1.f);
        WriteBEF(ps.data() + 4, 2.f);
        WriteBEF(ps.data() + 8, 3.f);
        NativeVertex::Layout play{};
        Expect(NativeVertex::FromHostComponents(VertexLoader_Components(posOnly), play), "pos layout");
        bool hasCol = false;
        for (uint32_t i = 0; i < play.attrCount; i++)
            if (play.attrs[i].semantic == NativeVertex::Semantic::Color0) hasCol = true;
        Expect(!hasCol, "no colour attr");

        HostVertex ph{};
        VertexLoader_Decode(posOnly, ps.data(), 1, &ph, skip);
        Expect(ph.col[0] == 0xFFFFFFFFu, "host default col");
        const NativeVertex::Layout* pi = NativeVertex::Intern(play);
        std::vector<uint8_t> pd(pi->stride), po(pi->stride);
        Expect(VertexLoader_DecodePacked(posOnly, ps.data(), 1, *pi, pd.data(), skip), "pos direct");
        Expect(NativeVertex::PackFromHostVertices(*pi, &ph, 1, po.data()), "pos oracle");
        Expect(std::memcmp(pd.data(), po.data(), pd.size()) == 0, "pos-only parity");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a7i_direct_native_vertex_loader_test: OK\n");
    return 0;
}
