// A91: sticky/interned Description reuse for identical StateSnapshots.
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

static GfxDrawBatch Make()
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
    b.vsKey.components = 1;
    b.vsKey.numTexGens = 1;
    b.vsKey.numColorChans = 1;
    b.vsKey.chan[0] = b.vsKey.chan[2] = 0x41;
    b.psKey.numTevStages = 1;
    b.psKey.numTexGens = 1;
    b.psKey.colorComb[0] = 0x00F000;
    b.psKey.alphaComb[0] = 0x00F000;
    b.psKey.tevOrder[0] = 0x41;
    b.psKey.alphaFunc = 7 | (7 << 3);
    b.psKey.pixelFormat = 1;
    b.hasShaderKeys = true;
    b.pixelFormat = 1;
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, b.pipelineSnap);
    b.cull = GfxCull::Back;
    b.colorWriteMask = 0xF;
    b.blendMode = b.pipelineSnap.blendEnable ? (uint16_t)(1u | (5u << 5) | (4u << 8)) : 0;
    return b;
}

int main()
{
    NativePipeline::ResetStats();
    NativeRender_ResetStats();
    GfxDrawBatch a = Make();
    GfxDrawBatch b = Make();
    if (!NativeRender_SealDrawBatch(a) || !NativeRender_SealDrawBatch(b)) return Fail("seal");
    if (!a.nativePipeline || a.nativePipeline != b.nativePipeline) return Fail("intern share");
    // A111 sticky Description reuse skips Intern on the second seal; Intern hit or sticky hit both OK.
    if (NativePipeline::GetStats().internHits < 1 && NativeRender_Stats().pipeStickyReuse < 1)
        return Fail("hit");

    std::printf("scr_a91_sticky_pipeline_snapshot_reuse_test OK\n");
    return 0;
}
