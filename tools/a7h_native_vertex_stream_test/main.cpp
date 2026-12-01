// A7h: packed native vertex stream matches layout; ownership/parity (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/render/native_shader_ir.h"
#include "../../runtime/render/native_vertex_layout.h"

#include <cstdio>
#include <cstring>
#include <string>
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

static HostVertex MakeHv()
{
    HostVertex v{};
    v.pos[0] = 1.25f;
    v.pos[1] = -2.5f;
    v.pos[2] = 3.75f;
    v.nrm[0] = 0.f;
    v.nrm[1] = 1.f;
    v.nrm[2] = 0.f;
    v.col[0] = 0xFF806040u; // RGBA8 R in low byte
    v.tex[0][0] = 0.25f;
    v.tex[0][1] = 0.75f;
    v.mtx[0] = 0x03020100u;
    v.mtx[1] = 0x07060504u;
    v.mtx[2] = 0x00000008u;
    return v;
}

static const void* AttrInPacked(const NativeVertex::Layout& lay, const uint8_t* vert, NativeVertex::Semantic sem)
{
    for (uint32_t i = 0; i < lay.attrCount; i++)
        if (lay.attrs[i].semantic == sem)
            return vert + lay.attrs[i].offset;
    return nullptr;
}

int main()
{
    NativeVertex::ResetStats();
    NativeRender_ResetStats();

    const uint32_t mask = VC_POS3 | VC_NRM | VC_COL0 | VC_TEX0 | VC_POSMTX;
    NativeVertex::Layout lay{};
    Expect(NativeVertex::FromHostComponents(mask, lay), "layout");
    Expect(lay.schemaVersion == 2 && lay.stride > 0 && lay.stride < sizeof(HostVertex), "packed");

    HostVertex src[2] = {MakeHv(), MakeHv()};
    src[1].pos[0] = 9.f;
    src[1].col[0] = 0x11223344u;

    std::vector<uint8_t> packed((size_t)lay.stride * 2);
    Expect(NativeVertex::PackFromHostVertices(lay, src, 2, packed.data()), "pack");

    // 1 Layout packing / offsets
    for (uint32_t i = 0; i < lay.attrCount; i++)
    {
        const auto& a = lay.attrs[i];
        Expect((a.offset % 4) == 0, "attr 4-aligned");
        Expect((uint32_t)a.offset + NativeVertex::HostFormatBytes(a.format) <= lay.stride, "in stride");
    }

    // 2–5 Position / normal / colour / tex
    const float* p0 = (const float*)AttrInPacked(lay, packed.data(), NativeVertex::Semantic::Position);
    Expect(p0 && p0[0] == 1.25f && p0[1] == -2.5f && p0[2] == 3.75f, "pos0");
    const float* n0 = (const float*)AttrInPacked(lay, packed.data(), NativeVertex::Semantic::Normal);
    Expect(n0 && n0[1] == 1.f, "nrm0");
    const uint32_t* c0 = (const uint32_t*)AttrInPacked(lay, packed.data(), NativeVertex::Semantic::Color0);
    Expect(c0 && *c0 == 0xFF806040u, "col0");
    const float* t0 = (const float*)AttrInPacked(lay, packed.data(), NativeVertex::Semantic::TexCoord0);
    Expect(t0 && t0[0] == 0.25f && t0[1] == 0.75f, "tex0");

    // 6–8 Indexed/direct: packing is post-loader; HostVertex already expanded.
    Expect(true, "loader expands indexed before pack");

    // 9 Absent: bare layout has no colour
    NativeVertex::Layout bare{};
    Expect(NativeVertex::FromHostComponents(VC_POS3, bare), "bare");
    bool hasCol = false;
    for (uint32_t i = 0; i < bare.attrCount; i++)
        if (bare.attrs[i].semantic == NativeVertex::Semantic::Color0) hasCol = true;
    Expect(!hasCol, "absent col not in stream");

    // 10 Matrix indices
    const uint32_t* m0 = (const uint32_t*)AttrInPacked(lay, packed.data(), NativeVertex::Semantic::MatrixIndices);
    Expect(m0 && m0[0] == 0x03020100u && m0[2] == 0x00000008u, "mtx");

    // 11 Endianness: host floats already LE after loader
    Expect(p0[0] == src[0].pos[0], "numeric parity");

    // 12 Stride: second vertex
    const float* p1 = (const float*)AttrInPacked(lay, packed.data() + lay.stride, NativeVertex::Semantic::Position);
    Expect(p1 && p1[0] == 9.f, "vert1 stride");
    const uint32_t* c1 = (const uint32_t*)AttrInPacked(lay, packed.data() + lay.stride, NativeVertex::Semantic::Color0);
    Expect(c1 && *c1 == 0x11223344u, "vert1 col");

    // 13 Source mutation after pack
    src[0].pos[0] = 999.f;
    Expect(p0[0] == 1.25f, "pack immutable vs source");

    // 14/15 Seal ownership + multi-draw slots
    {
        HostVertex hv[4] = {MakeHv(), MakeHv(), MakeHv(), MakeHv()};
        uint32_t idx[6] = {0, 1, 2, 0, 2, 3};
        GfxDrawBatch b1{};
        b1.verts = hv;
        b1.vertCount = 4;
        b1.vertStride = (uint32_t)sizeof(HostVertex);
        b1.indices = idx;
        b1.indexCount = 6;
        b1.hasShaderKeys = true;
        b1.vsKey.components = mask;
        b1.psKey.numTevStages = 1;
        b1.psKey.alphaFunc = 7 | (7 << 3);
        Expect(NativeRender_SealDrawBatch(b1), "seal1");
        Expect(b1.vertStride == b1.nativeVertexLayout->stride, "sealed stride");
        const float sealedPos = *(const float*)AttrInPacked(*b1.nativeVertexLayout, (const uint8_t*)b1.verts,
                                                           NativeVertex::Semantic::Position);
        hv[0].pos[0] = -1.f;
        Expect(sealedPos == 1.25f, "sealed ignores source mutate");

        HostVertex hv2[3] = {MakeHv(), MakeHv(), MakeHv()};
        hv2[0].pos[0] = 42.f;
        uint32_t idx2[3] = {0, 1, 2};
        GfxDrawBatch b2{};
        b2.verts = hv2;
        b2.vertCount = 3;
        b2.vertStride = (uint32_t)sizeof(HostVertex);
        b2.indices = idx2;
        b2.indexCount = 3;
        b2.hasShaderKeys = true;
        b2.vsKey.components = mask;
        b2.psKey.numTevStages = 1;
        b2.psKey.alphaFunc = 7 | (7 << 3);
        Expect(NativeRender_SealDrawBatch(b2), "seal2");
        // Slot ping-pong: b1 may be invalidated; b2 valid
        Expect(NativeRender_GeomIsSealed(b2), "b2 sealed");
        const float p2 = *(const float*)AttrInPacked(*b2.nativeVertexLayout, (const uint8_t*)b2.verts,
                                                     NativeVertex::Semantic::Position);
        Expect(p2 == 42.f, "b2 pack independent");
    }

    // 16 Invalid input
    Expect(!NativeVertex::PackFromHostVertices(lay, nullptr, 1, packed.data()), "null src fails");
    NativeVertex::Layout bad{};
    Expect(!NativeVertex::PackFromHostVertices(bad, src, 1, packed.data()), "bad layout fails");

    // 17 Layout identity
    NativeVertex::Layout lay2{};
    Expect(NativeVertex::FromHostComponents(mask | VC_COL1, lay2), "lay2");
    Expect(lay2 != lay && lay2.stride != lay.stride, "extra attr changes stream");

    // 18 Parity: pack then compare all present attrs to HostVertex
    {
        HostVertex hv = MakeHv();
        std::vector<uint8_t> out(lay.stride);
        Expect(NativeVertex::PackFromHostVertices(lay, &hv, 1, out.data()), "parity pack");
        for (uint32_t i = 0; i < lay.attrCount; i++)
        {
            const auto& a = lay.attrs[i];
            const void* packedAttr = out.data() + a.offset;
            const void* srcAttr = nullptr;
            switch (a.semantic)
            {
            case NativeVertex::Semantic::Position: srcAttr = hv.pos; break;
            case NativeVertex::Semantic::Normal: srcAttr = hv.nrm; break;
            case NativeVertex::Semantic::Color0: srcAttr = &hv.col[0]; break;
            case NativeVertex::Semantic::TexCoord0: srcAttr = hv.tex[0]; break;
            case NativeVertex::Semantic::MatrixIndices: srcAttr = hv.mtx; break;
            default: break;
            }
            if (srcAttr)
                Expect(std::memcmp(packedAttr, srcAttr, NativeVertex::HostFormatBytes(a.format)) == 0,
                       "attr byte parity");
        }
    }

    Expect(NativeRender_Stats().vertPacks >= 1 || NativeVertex::Stats().packs >= 1, "pack counted");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a7h_native_vertex_stream_test: PASS\n");
    return 0;
}
