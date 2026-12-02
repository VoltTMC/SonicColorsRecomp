// A91: flipping each StateSnapshot field changes Description identity.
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

static GfxDrawBatch Base()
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
    b.depthTest = true;
    b.depthWrite = true;
    b.depthCompare = 3;
    b.blendEnable = true;
    b.blendMode = (uint16_t)(1u | (5u << 5) | (4u << 8));
    b.colorWriteMask = 0xF;
    return b;
}

int main()
{
    GfxDrawBatch b = Base();
    if (!NativeRender_SealDrawBatch(b) || !b.nativePipeline) return Fail("seal");
    const uint64_t h0 = NativePipeline::Hash(*b.nativePipeline);

    struct Mut
    {
        const char* name;
        void (*fn)(NativePipeline::StateSnapshot&);
    };
    Mut muts[] = {
        {"cull", [](NativePipeline::StateSnapshot& s) { s.cull = NativePipeline::CullMode::Front; }},
        {"blend",
         [](NativePipeline::StateSnapshot& s) {
             s.srcColorFactor = NativePipeline::BlendFactor::One;
         }},
        {"depth",
         [](NativePipeline::StateSnapshot& s) {
             s.depthCompare = NativePipeline::CompareOp::Always;
         }},
        {"mask", [](NativePipeline::StateSnapshot& s) { s.colorWriteMask = 0x7; }},
        {"logic",
         [](NativePipeline::StateSnapshot& s) {
             s.logicOpEnable = 1;
             s.logicOp = NativePipeline::LogicOp::Xor;
         }},
    };
    for (const auto& m : muts)
    {
        GfxDrawBatch c = Base();
        m.fn(c.pipelineSnap);
        c.nativePipeline = nullptr;
        c.nativeShader = nullptr;
        if (!NativeRender_SealDrawBatch(c) || !c.nativePipeline) return Fail(m.name);
        if (NativePipeline::Hash(*c.nativePipeline) == h0) return Fail(m.name);
    }

    // Identical snapshots → same identity
    GfxDrawBatch d = Base();
    if (!NativeRender_SealDrawBatch(d) || !d.nativePipeline) return Fail("d");
    if (NativePipeline::Hash(*d.nativePipeline) != h0) return Fail("eq");

    std::printf("scr_a91_pipeline_fingerprint_from_snapshot_test OK\n");
    return 0;
}
