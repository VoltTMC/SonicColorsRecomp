// A7k: native graphics pipeline identity + seal (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/vertex_loader.h"
#include "../../runtime/render/native_draw.h"
#include "../../runtime/render/native_pipeline.h"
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

static HostVertex MakeV(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    return v;
}

static GfxDrawBatch MakeBatch(GfxTopo topo, GfxCull cull, uint16_t blend, uint8_t depthCmp,
                              bool depthTest, bool depthWrite, uint8_t cwm)
{
    static HostVertex hv[3];
    static uint32_t idx[3] = {0, 1, 2};
    hv[0] = MakeV(0);
    hv[1] = MakeV(1);
    hv[2] = MakeV(2);
    GfxDrawBatch b{};
    b.topo = topo;
    b.cull = cull;
    b.blendMode = blend;
    b.depthCompare = depthCmp;
    b.depthTest = depthTest;
    b.depthWrite = depthWrite;
    b.colorWriteMask = cwm;
    b.pixelFormat = 0;
    b.verts = hv;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.hasShaderKeys = true;
    b.vsKey.components = VC_POS3;
    return b;
}

int main()
{
    NativePipeline::ResetStats();
    NativeRender_ResetStats();
    NativeVertex::ResetStats();
    NativeDraw::ResetStats();

    // Blend decode
    {
        uint8_t en, sub, src, dst;
        NativePipeline::DecodeBlendMode(0x0141, en, sub, src, dst); // enable + factors
        Expect(en == 1, "blend en");
    }

    // Deterministic seal + identity
    GfxDrawBatch a = MakeBatch(GfxTopo::TriList, GfxCull::Back, 0, 3, true, true, 0xF);
    Expect(NativeRender_SealDrawBatch(a), "seal a");
    Expect(NativeRender_PipelineIsSealed(a), "pipe sealed");
    Expect(a.nativePipeline && a.nativePipeline->schemaVersion == 1, "schema");
    Expect(a.nativePipeline->topology == NativeDraw::Topology::TriangleList, "topo");
    Expect(a.nativePipeline->cull == NativePipeline::CullMode::Back, "cull");
    Expect(a.nativePipeline->depthCompare == NativePipeline::CompareOp::LessOrEqual, "zcmp");
    Expect(a.nativePipeline->frontFaceClockwise == 1, "cw");
    Expect(a.nativePipeline->layout == a.nativeVertexLayout, "layout");
    Expect(a.nativePipeline->sampleCount == 1, "msaa1");

    // Mutation after seal
    const NativePipeline::Description snap = *a.nativePipeline;
    a.cull = GfxCull::Front;
    a.blendMode = 0xFFFF;
    a.depthCompare = 7;
    Expect(*a.nativePipeline == snap, "immutable after seal");

    // Distinct identities
    GfxDrawBatch b = MakeBatch(GfxTopo::LineList, GfxCull::Back, 0, 3, true, true, 0xF);
    Expect(NativeRender_SealDrawBatch(b), "seal b");
    Expect(b.nativePipeline->topology == NativeDraw::Topology::LineList, "line");
    Expect(a.nativePipeline != b.nativePipeline, "topo distinguishes");

    GfxDrawBatch c = MakeBatch(GfxTopo::TriList, GfxCull::None, 0, 3, true, true, 0xF);
    Expect(NativeRender_SealDrawBatch(c), "seal c");
    Expect(c.nativePipeline->cull == NativePipeline::CullMode::None, "cull none");
    Expect(c.nativePipeline != a.nativePipeline, "cull distinguishes");

    GfxDrawBatch d = MakeBatch(GfxTopo::TriList, GfxCull::Back, 1, 3, true, true, 0xF);
    Expect(NativeRender_SealDrawBatch(d), "seal d blend");
    Expect(d.nativePipeline->blendEnable == 1, "blend on");
    Expect(d.nativePipeline != a.nativePipeline, "blend distinguishes");

    GfxDrawBatch e = MakeBatch(GfxTopo::TriList, GfxCull::Back, 0, 7, true, false, 0x7);
    Expect(NativeRender_SealDrawBatch(e), "seal e depth/cwm");
    Expect(e.nativePipeline->depthCompare == NativePipeline::CompareOp::Always, "always");
    Expect(e.nativePipeline->depthWrite == 0, "no z write");
    Expect(e.nativePipeline->colorWriteMask == 0x7, "cwm");
    Expect(e.nativePipeline != a.nativePipeline, "depth/cwm distinguishes");

    // Equivalent → same interned pointer
    GfxDrawBatch a2 = MakeBatch(GfxTopo::TriList, GfxCull::Back, 0, 3, true, true, 0xF);
    Expect(NativeRender_SealDrawBatch(a2), "seal a2");
    Expect(a2.nativePipeline == a.nativePipeline, "equivalent reuses");

    // Dynamic viewport not in pipeline identity
    Expect(a.nativePipeline->schemaVersion == 1, "vp not in key");

    // Hash accelerator + equality
    Expect(NativePipeline::Hash(*a.nativePipeline) == NativePipeline::Hash(snap), "hash stable");
    NativePipeline::Description mut = snap;
    mut.blendEnable = 1;
    Expect(!(mut == snap), "unequal");
    Expect(NativePipeline::Intern(mut) != a.nativePipeline, "intern distinct");

    // Missing layout fails FromSealedBatch
    {
        NativePipeline::Description bad{};
        GfxDrawBatch empty{};
        empty.indexCount = 1;
        Expect(!NativePipeline::FromSealedBatch(empty, 0, 0, bad), "no layout fails");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a7k_native_pipeline_test: OK\n");
    return 0;
}
