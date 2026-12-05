// A111: sticky pipe + XF/material isolation under Sync Record→Execute.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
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

static GfxDrawBatch Make(uint32_t colorComb, uint16_t cmode0)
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
    b.pixelFormat = 1;
    b.colorWriteMask = 0xF;
    NativePipeline::CaptureStateSnapshot(cmode0, (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, b.pipelineSnap);
    b.cull = GfxCull::Back;
    return b;
}

int main()
{
    NativeRender_ResetStats();

    float live[0x680];
    for (uint32_t i = 0; i < 0x680; i++)
        live[i] = (float)(100 + i);

    const uint16_t cmode = (uint16_t)(1u | (5u << 5) | (4u << 8));
    GfxDrawBatch a = Make(0x00F000, cmode);
    a.xfmem = live;
    a.xfFloatCount = 0x680;
    a.xfDirty = true;
    a.xfGeneration = 10;
    Expect(NativeRender_SealDrawBatch(a), "seal A");
    const NativePipeline::Description* pipeA = a.nativePipeline;
    NativePipeline::StateSnapshot snapA = a.pipelineSnap;
    float ownedXfA[0x680];
    std::memcpy(ownedXfA, a.xfmem, sizeof(ownedXfA));

    // Pipeline state S1 + XF S1.
    live[0] = 200.0f;
    GfxDrawBatch b = Make(0x00F000, 0); // blend off
    b.xfmem = live;
    b.xfFloatCount = 0x680;
    b.xfDirty = true;
    b.xfGeneration = 11;
    Expect(NativeRender_SealDrawBatch(b), "seal B");
    Expect(b.nativePipeline != pipeA, "distinct Descriptions");
    Expect(b.pipelineSnap != snapA, "distinct snaps");
    Expect(ownedXfA[0] == 100.0f, "owned XF A retains S0");
    Expect(a.xfmem[0] == 200.0f, "shared XF snap overwritten — deferral unsafe");
    // Interned Descriptions are immutable — A still points at S0 Description.
    Expect(a.nativePipeline == pipeA, "A Description pointer stable");
    Expect(a.nativePipeline->blendEnable == pipeA->blendEnable, "A Description fields stable");

    NativeRender_ResetStats();
    GfxDrawBatch c = Make(0x00F000, cmode);
    c.xfmem = live;
    c.xfFloatCount = 16;
    c.xfDirty = true;
    c.xfGeneration = 12;
    std::string err;
    Expect(NativeRender_SubmitDraw(c, err), "SubmitDraw Sync ok");
    Expect(NativeRender_Stats().drawsSubmitted >= 1, "draw submitted");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a111_draw_state_isolation_test OK\n");
    return 0;
}
