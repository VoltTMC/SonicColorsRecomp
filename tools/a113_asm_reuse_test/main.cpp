// A113: AssembleDrawPacket sticky Layout / RT / Bindings reuse.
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

static bool SealAndAssemble(GfxDrawBatch& b, NativeDrawPacket& pkt)
{
    if (!NativeRender_SealDrawBatch(b)) return false;
    return NativeRender_AssembleDrawPacket(b, pkt);
}

static GfxDrawBatch Make(uint32_t colorComb, float vs0)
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
    b.ps.colors[0][0] = (int32_t)(vs0 * 10.0f);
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
    NativeShader::ResetStats();

    NativeDrawPacket p0{};
    GfxDrawBatch a = Make(0x00F000, 1.0f);
    Expect(SealAndAssemble(a, p0), "first assemble");
    Expect(p0.sealed && p0.resourceLayout && p0.renderTarget, "first packet complete");
    Expect(NativeRender_Stats().asmLayoutMiss == 1, "first layout miss");
    Expect(NativeRender_Stats().asmRtMiss == 1, "first rt miss");
    Expect(NativeRender_Stats().asmBindMiss == 1, "first bind miss");
    const NativeResource::Layout* lay0 = p0.resourceLayout;
    const NativeRenderTarget::Target* rt0 = p0.renderTarget;
    const NativeShader::Program* prog0 = p0.shader;

    // Same sealed batch reassembled → layout/RT sticky reuse.
    NativeDrawPacket p1{};
    Expect(NativeRender_AssembleDrawPacket(a, p1), "reassemble same sealed batch");
    Expect(p1.shader == prog0, "same program");
    Expect(p1.resourceLayout == lay0, "layout sticky");
    Expect(p1.renderTarget == rt0, "rt sticky");
    Expect(NativeRender_Stats().asmLayoutReuse == 1, "layout reuse counted");
    Expect(NativeRender_Stats().asmRtReuse == 1, "rt reuse counted");
    Expect(p1.resourceBindings.sealed == 1, "bindings rebuilt");
    Expect(NativeRender_DrawPacketIsComplete(p1), "second complete");

    // New Flush-style batch with same shader IR still sticky-hits layout (Program*).
    NativeDrawPacket p1b{};
    GfxDrawBatch b = Make(0x00F000, 2.0f);
    Expect(SealAndAssemble(b, p1b), "vs-change assemble");
    Expect(p1b.shader == prog0, "same program after vs change");
    Expect(p1b.resourceLayout == lay0, "layout sticky across vs change");
    Expect(NativeRender_Stats().asmLayoutReuse >= 2, "layout reuse again");

    // SubmitDraw assembles into LastDrawPacket without mirror-copy accounting.
    NativeRender_ResetStats();
    GfxDrawBatch c = Make(0x00F000, 1.0f);
    std::string err;
    Expect(NativeRender_SubmitDraw(c, err), "submit");
    Expect(NativeRender_LastDrawPacket().sealed == 1, "last sealed");
    Expect(NativeRender_Stats().asmLastCopyNs == 0, "no last-packet mirror on SubmitDraw");
    Expect(NativeRender_Stats().asmLayoutReuse + NativeRender_Stats().asmLayoutMiss >= 1, "layout path");

    // Changed material identity → new Program → layout miss.
    NativeRender_ResetStats();
    NativeDrawPacket p2{};
    GfxDrawBatch d = Make(0x00F000, 1.0f);
    Expect(SealAndAssemble(d, p2), "seed");
    NativeDrawPacket p3{};
    GfxDrawBatch e = Make(0x00E100, 1.0f);
    Expect(SealAndAssemble(e, p3), "new snap");
    Expect(p3.shader != p2.shader, "distinct program");
    Expect(NativeRender_Stats().asmLayoutMiss >= 2, "layout rebuilt for new program");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a113_asm_reuse_test OK\n");
    return 0;
}
