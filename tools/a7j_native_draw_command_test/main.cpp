// A7j: native draw commands, index validation, GX prim expansion (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/render/native_draw.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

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

static_assert(!std::is_same_v<NativeDraw::Topology, int>, "host enum");

static HostVertex MakeV(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    v.pos[1] = 1.f;
    v.pos[2] = 2.f;
    v.col[0] = 0xFFFFFFFFu;
    return v;
}

int main()
{
    NativeDraw::ResetStats();
    NativeRender_ResetStats();
    NativeVertex::ResetStats();

    // 1 No GX types in NativeDraw::Command
    Expect(sizeof(NativeDraw::Command) > 0, "cmd size");
    Expect((int)NativeDraw::Topology::TriangleList == 0, "topo tri");
    Expect((int)NativeDraw::IndexType::U32 == 2, "idx u32");

    // 10–14 GX prim expansion connectivity
    {
        std::vector<uint32_t> idx;
        NativeDraw::Topology topo{};
        Expect(NativeDraw::ExpandGxPrimitive(2, 0, 3, nullptr, idx, topo), "tri list");
        Expect(topo == NativeDraw::Topology::TriangleList && idx.size() == 3, "tri3");
        Expect(idx[0] == 0 && idx[1] == 1 && idx[2] == 2, "tri order");

        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(3, 10, 4, nullptr, idx, topo), "strip");
        // strip 4 verts → 2 tris: (10,11,12), (12,11,13) after odd swap
        Expect(idx.size() == 6, "strip idx");
        Expect(idx[0] == 10 && idx[1] == 11 && idx[2] == 12, "strip0");
        Expect(idx[3] == 12 && idx[4] == 11 && idx[5] == 13, "strip1 winding");

        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(4, 0, 4, nullptr, idx, topo), "fan");
        Expect(idx.size() == 6, "fan idx");
        Expect(idx[0] == 0 && idx[1] == 1 && idx[2] == 2, "fan0");
        Expect(idx[3] == 0 && idx[4] == 2 && idx[5] == 3, "fan1");

        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(0, 0, 4, nullptr, idx, topo), "quad");
        Expect(idx.size() == 6, "quad→2tris");
        Expect(idx[0] == 0 && idx[1] == 1 && idx[2] == 2, "quad t0");
        Expect(idx[3] == 0 && idx[4] == 2 && idx[5] == 3, "quad t1");

        // 4k+3 quad vertices: the last three draw a triangle (Dolphin AddQuads).
        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(0, 10, 7, nullptr, idx, topo), "quad tail");
        Expect(idx.size() == 9, "quad tail count");
        Expect(idx[6] == 14 && idx[7] == 15 && idx[8] == 16, "quad tail tri");
        idx.clear();
        uint8_t qskip[7] = {0, 0, 0, 0, 0, 0, 0};
        Expect(NativeDraw::ExpandGxPrimitive(1, 0, 7, qskip, idx, topo), "quad tail skip path");
        Expect(idx.size() == 9 && idx[6] == 4 && idx[8] == 6, "quad tail skip tri");
        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(0, 0, 6, nullptr, idx, topo), "quad 4k+2");
        Expect(idx.size() == 6, "quad 4k+2 drops two");

        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(5, 0, 4, nullptr, idx, topo), "lines");
        Expect(topo == NativeDraw::Topology::LineList && idx.size() == 4, "lines");
        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(6, 0, 3, nullptr, idx, topo), "line strip");
        Expect(idx.size() == 4 && idx[0] == 0 && idx[1] == 1 && idx[2] == 1 && idx[3] == 2, "ls");
        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(7, 5, 3, nullptr, idx, topo), "points");
        Expect(topo == NativeDraw::Topology::PointList && idx.size() == 3 && idx[0] == 5, "pts");

        // skip marks
        uint8_t skip[3] = {0, 1, 0};
        idx.clear();
        Expect(NativeDraw::ExpandGxPrimitive(2, 0, 3, skip, idx, topo), "skip tri");
        Expect(idx.empty(), "skipped tri");
    }

    // 5–8 Index type + validation + seal ranges
    {
        HostVertex hv[3] = {MakeV(0), MakeV(1), MakeV(2)};
        uint32_t idx[3] = {0, 1, 2};
        NativeVertex::Layout lay{};
        Expect(NativeVertex::FromHostComponents(VC_POS3, lay), "lay");
        const NativeVertex::Layout* il = NativeVertex::Intern(lay);

        GfxDrawBatch b{};
        b.topo = GfxTopo::TriList;
        b.verts = hv;
        b.vertCount = 3;
        b.vertStride = (uint32_t)sizeof(HostVertex);
        b.indices = idx;
        b.indexCount = 3;
        b.hasShaderKeys = true;
        b.vsKey.components = VC_POS3;
        b.nativeVertexLayout = il;
        Expect(NativeRender_SealDrawBatch(b), "seal");
        Expect(NativeRender_DrawCommandIsSealed(b), "draw sealed");
        Expect(b.nativeDraw && b.nativeDraw->indexType == NativeDraw::IndexType::U32, "u32");
        Expect(b.nativeDraw->topology == NativeDraw::Topology::TriangleList, "topo");
        Expect(b.nativeDraw->indexCount == 3 && b.nativeDraw->vertexCount == 3, "counts");
        Expect(b.nativeDraw->indexByteSize == 12, "idx bytes");
        Expect(NativeRender_GeomIsSealed(b), "geom");

        // 2–4 Source mutation after seal
        idx[0] = 99;
        hv[0].pos[0] = 999.f;
        Expect(b.indices[0] == 0, "idx immutable");
        const float* p = (const float*)b.verts;
        Expect(p[0] == 0.f, "vert immutable");
    }

    // 17 Invalid indices fail seal
    {
        HostVertex hv[2] = {MakeV(0), MakeV(1)};
        uint32_t bad[3] = {0, 1, 2}; // 2 OOB
        NativeVertex::Layout lay{};
        NativeVertex::FromHostComponents(VC_POS3, lay);
        GfxDrawBatch b{};
        b.topo = GfxTopo::TriList;
        b.verts = hv;
        b.vertCount = 2;
        b.vertStride = (uint32_t)sizeof(HostVertex);
        b.indices = bad;
        b.indexCount = 3;
        b.hasShaderKeys = true;
        b.vsKey.components = VC_POS3;
        Expect(!NativeRender_SealDrawBatch(b), "oob fail");
        Expect(NativeRender_Stats().indexValidationFails >= 1, "val fail stat");
        Expect(b.nativeDraw == nullptr, "no cmd");
    }

    // 19–20 Pipeline topology identity via Command equality
    {
        NativeDraw::Command a{}, b{};
        Expect(NativeDraw::BuildCommand(NativeDraw::Topology::TriangleList, NativeDraw::IndexType::U32, 3, 3,
                                        16, nullptr, a),
               "build a");
        Expect(NativeDraw::BuildCommand(NativeDraw::Topology::LineList, NativeDraw::IndexType::U32, 3, 3, 16,
                                        nullptr, b),
               "build b");
        Expect(a != b, "topo distinguishes");
        const NativeDraw::Command* ia = NativeDraw::Intern(a);
        const NativeDraw::Command* ib = NativeDraw::Intern(a);
        Expect(ia == ib, "intern reuse");
        NativeDraw::Command c = a;
        c.indexCount = 6;
        Expect(NativeDraw::Intern(c) != ia, "count distinguishes");
    }

    // 16 Empty draw
    {
        GfxDrawBatch empty{};
        Expect(NativeRender_SealDrawBatch(empty), "empty seal");
        Expect(empty.nativeDraw == nullptr, "empty cmd");
    }

    // 22 A7i path still packs when sealing HostVertex (oracle)
    {
        HostVertex hv[1] = {MakeV(3)};
        uint32_t idx[1] = {0};
        NativeVertex::Layout lay{};
        NativeVertex::FromHostComponents(VC_POS3 | VC_POSMTX, lay);
        GfxDrawBatch b{};
        b.topo = GfxTopo::PointList;
        b.verts = hv;
        b.vertCount = 1;
        b.vertStride = (uint32_t)sizeof(HostVertex);
        b.indices = idx;
        b.indexCount = 1;
        b.hasShaderKeys = true;
        b.vsKey.components = VC_POS3 | VC_POSMTX;
        Expect(NativeRender_SealDrawBatch(b), "point seal");
        Expect(b.nativeDraw && b.nativeDraw->topology == NativeDraw::Topology::PointList, "point topo");
        Expect(b.vertStride < sizeof(HostVertex), "still packed");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a7j_native_draw_command_test: OK\n");
    return 0;
}
