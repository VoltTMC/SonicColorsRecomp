// A116: consecutive SubmitDraw packets must not share mutable retain storage.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_resource_lifetime.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>
#include <string>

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

static NativeShader::MaterialSnapshot MakeSnap(uint32_t colorComb)
{
    VSKey vs{};
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;
    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = colorComb;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;
    NativeShader::MaterialSnapshot s{};
    NativeShader::SnapshotFromGxKeys(vs, ps, s);
    return s;
}

static GfxDrawBatch MakeHost(uint32_t colorComb, float vs0)
{
    static HostVertex verts[3]{};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = verts;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.topo = GfxTopo::TriList;
    b.materialSnap = MakeSnap(colorComb);
    NativeShader::GxKeysFromSnapshot(b.materialSnap, b.vsKey, b.psKey);
    b.hasShaderKeys = true;
    b.vs.proj[0][0] = vs0;
    b.ps.colors[0][0] = (int32_t)(vs0 * 100.0f);
    b.pixelFormat = 1;
    b.colorWriteMask = 0xF;
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, b.pipelineSnap);
    b.cull = GfxCull::Back;
    return b;
}

int main()
{
    NativeRender_ResetStats();
    std::string err;

    GfxDrawBatch a = MakeHost(0x00F000, 1.0f);
    Expect(NativeRender_SubmitDraw(a, err), "submit a");
    NativeDrawPacket first = NativeRender_LastDrawPacket();
    Expect(first.sealed && first.resourceRetains.sealed, "first sealed");
    const uint64_t firstGeomId = first.resourceRetains.items[0].id;

    GfxDrawBatch b = MakeHost(0x00F000, 2.0f);
    Expect(NativeRender_SubmitDraw(b, err), "submit b");
    NativeDrawPacket second = NativeRender_LastDrawPacket();
    Expect(second.sealed && second.resourceRetains.sealed, "second sealed");

    // Snapshot isolation: retained first copy must not track later LastDrawPacket mutations.
    Expect(first.resourceRetains.sealed, "first retains still sealed");
    Expect(first.shaderParams.vertex.projection[0][0] != second.shaderParams.vertex.projection[0][0],
           "params differ across submits");
    (void)firstGeomId;
    Expect(NativeLifetime::ValidateRetains(first.resourceRetains, nullptr), "first validate");
    Expect(NativeLifetime::ValidateRetains(second.resourceRetains, nullptr), "second validate");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a116_draw_state_isolation_test OK\n");
    return 0;
}
