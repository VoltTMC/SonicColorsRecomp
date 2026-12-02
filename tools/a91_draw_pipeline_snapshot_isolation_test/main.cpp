// A91: sealed Description ignores post-seal GX/legacy field mutation.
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

int main()
{
    static HostVertex verts[3]{};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b1{};
    b1.verts = verts;
    b1.vertCount = 3;
    b1.vertStride = (uint32_t)sizeof(HostVertex);
    b1.indices = idx;
    b1.indexCount = 3;
    b1.topo = GfxTopo::TriList;
    b1.vsKey.components = 1;
    b1.vsKey.numTexGens = 1;
    b1.vsKey.numColorChans = 1;
    b1.vsKey.chan[0] = b1.vsKey.chan[2] = 0x41;
    b1.psKey.numTevStages = 1;
    b1.psKey.numTexGens = 1;
    b1.psKey.colorComb[0] = 0x00F000;
    b1.psKey.alphaComb[0] = 0x00F000;
    b1.psKey.tevOrder[0] = 0x41;
    b1.psKey.alphaFunc = 7 | (7 << 3);
    b1.psKey.pixelFormat = 1;
    b1.hasShaderKeys = true;
    b1.pixelFormat = 1;
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, b1.pipelineSnap);
    b1.cull = GfxCull::Back;
    b1.colorWriteMask = 0xF;
    b1.blendMode = (uint16_t)(1u | (5u << 5) | (4u << 8));

    if (!NativeRender_SealDrawBatch(b1) || !b1.nativePipeline) return Fail("seal1");
    const NativePipeline::Description snap = *b1.nativePipeline;
    const NativePipeline::StateSnapshot snapS = b1.pipelineSnap;

    GfxDrawBatch b2 = b1;
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 2, 1, b2.pipelineSnap);
    b2.cull = GfxCull::Front;
    b2.nativePipeline = nullptr;
    b2.nativeShader = nullptr;
    if (!NativeRender_SealDrawBatch(b2) || !b2.nativePipeline) return Fail("seal2");
    if (b2.nativePipeline->cull != NativePipeline::CullMode::Front) return Fail("front");
    if (*b1.nativePipeline != snap) return Fail("mutated");
    if (b1.pipelineSnap != snapS) return Fail("snap mut");

    // Mutate legacy GX-shaped fields after seal — Description must ignore.
    b1.blendMode = 0;
    b1.cull = GfxCull::Front;
    b1.pipelineSnap.cull = NativePipeline::CullMode::Front;
    if (*b1.nativePipeline != snap) return Fail("post");

    NativeDrawPacket pkt{};
    if (!NativeRender_AssembleDrawPacket(b1, pkt)) return Fail("pkt");
    if (!pkt.pipeline || *pkt.pipeline != snap) return Fail("pkt ir");

    std::printf("scr_a91_draw_pipeline_snapshot_isolation_test OK\n");
    return 0;
}
