// A88: sealed pipeline description ignores later GX-shaped batch field mutation.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"

#include <cstdio>
#include <cstring>
#include <string>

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

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static VSKey MakeVs()
{
    VSKey k{};
    k.components = 1 | 8;
    k.numTexGens = 1;
    k.numColorChans = 1;
    k.texMtxInfo[0] = (0 << 4) | (5 << 7);
    k.chan[0] = k.chan[2] = 0x41;
    return k;
}

static PSKey MakePs()
{
    PSKey k{};
    k.numTevStages = 1;
    k.numTexGens = 1;
    k.colorComb[0] = 0x00F000;
    k.alphaComb[0] = 0x00F000;
    k.tevOrder[0] = 0x40;
    k.alphaFunc = 7 | (7 << 3);
    k.pixelFormat = 1;
    return k;
}

int main()
{
    static HostVertex verts[3]{};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.vsKey = MakeVs();
    b.psKey = MakePs();
    b.hasShaderKeys = true;
    b.verts = verts;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.topo = GfxTopo::TriList;
    b.depthTest = true;
    b.depthWrite = true;
    b.depthCompare = 3;
    b.blendEnable = true;
    b.blendMode = (uint16_t)(1u | (5u << 5) | (4u << 8) | (1u << 3) | (1u << 4));
    b.colorWriteMask = 0xF;
    b.pixelFormat = 1;

    if (!NativeRender_SealDrawBatch(b)) return Fail("seal");
    if (!b.nativePipeline || b.nativePipeline->schemaVersion != 3) return Fail("pipe");
    const NativePipeline::Description snap = *b.nativePipeline;
    if (snap.srcColorFactor != NativePipeline::BlendFactor::SrcAlpha) return Fail("src");

    b.blendMode = 0xFFFF;
    b.depthCompare = 7;
    b.colorWriteMask = 0;
    if (*b.nativePipeline != snap) return Fail("mutated");

    NativeDrawPacket pkt{};
    if (!NativeRender_AssembleDrawPacket(b, pkt)) return Fail("pkt");
    if (!pkt.pipeline || *pkt.pipeline != snap) return Fail("pkt snap");

    std::printf("scr_a88_draw_pipeline_snapshot_isolation_test OK\n");
    return 0;
}
