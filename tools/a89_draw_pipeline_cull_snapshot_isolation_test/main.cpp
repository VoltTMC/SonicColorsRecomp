// A89: sealed cull ignores later batch.cull mutation.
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
    b.cull = GfxCull::Back;
    b.depthTest = true;
    b.depthWrite = true;
    b.depthCompare = 3;
    b.colorWriteMask = 0xF;
    b.pixelFormat = 1;

    if (!NativeRender_SealDrawBatch(b)) return Fail("seal");
    if (!b.nativePipeline || b.nativePipeline->schemaVersion != 3) return Fail("schema");
    if (b.nativePipeline->cull != NativePipeline::CullMode::Back) return Fail("cull");
    const NativePipeline::Description snap = *b.nativePipeline;

    b.cull = GfxCull::Front;
    if (*b.nativePipeline != snap) return Fail("mutated");
    if (b.nativePipeline->cull != NativePipeline::CullMode::Back) return Fail("still back");

    NativeDrawPacket pkt{};
    if (!NativeRender_AssembleDrawPacket(b, pkt)) return Fail("pkt");
    if (!pkt.pipeline || pkt.pipeline->cull != NativePipeline::CullMode::Back) return Fail("pkt");

    std::printf("scr_a89_draw_pipeline_cull_snapshot_isolation_test OK\n");
    return 0;
}
