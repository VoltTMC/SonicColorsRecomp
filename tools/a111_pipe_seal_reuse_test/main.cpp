// A111: SealPipeline sticky Description reuse with complete identity.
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
    b.blendMode = cmode0;
    b.depthTest = b.pipelineSnap.depthTest != 0;
    b.depthWrite = b.pipelineSnap.depthWrite != 0;
    b.depthCompare = static_cast<uint8_t>(b.pipelineSnap.depthCompare);
    b.blendEnable = b.pipelineSnap.blendEnable != 0;
    return b;
}

int main()
{
    // Default-on SCR_A111_PIPE_SEAL_REUSE (no setenv — MinGW lacks POSIX setenv).
    NativeRender_ResetStats();
    NativeShader::ResetStats();
    NativePipeline::ResetStats();

    const uint16_t cmode = (uint16_t)(1u | (5u << 5) | (4u << 8));
    GfxDrawBatch a = Make(0x00F000, cmode);
    Expect(NativeRender_SealDrawBatch(a), "seal A");
    Expect(a.nativePipeline != nullptr, "A pipeline");
    Expect(NativeRender_Stats().pipeSeals == 1, "first FromSealedBatch+Intern");
    Expect(NativeRender_Stats().pipeStickyReuse == 0, "no sticky yet");
    Expect(NativeRender_Stats().pipeStickyMiss == 1, "first miss");
    const NativePipeline::Description* descA = a.nativePipeline;

    // Identical pipeline inputs, different vs constants (A110 mat miss, A111 pipe hit).
    GfxDrawBatch b = Make(0x00F000, cmode);
    b.vs.proj[0][0] = 9.0f;
    Expect(NativeRender_SealDrawBatch(b), "seal B");
    Expect(NativeRender_Stats().pipeStickyReuse == 1, "sticky hit");
    Expect(b.nativePipeline == descA, "same interned Description");
    Expect(NativeRender_Stats().pipeSeals == 1, "no second full seal");

    // Changed blend StateSnapshot → sticky miss + new seal.
    GfxDrawBatch c = Make(0x00F000, 0); // blend off
    Expect(NativeRender_SealDrawBatch(c), "seal C blend change");
    Expect(NativeRender_Stats().pipeStickyMiss >= 2, "blend miss");
    Expect(NativeRender_Stats().pipeSeals == 2, "resealed");
    Expect(c.nativePipeline != descA, "distinct Description");

    // Same material identity change (shader) with restored blend → miss.
    NativeRender_ResetStats();
    GfxDrawBatch d = Make(0x00F000, cmode);
    Expect(NativeRender_SealDrawBatch(d), "seal D");
    GfxDrawBatch e = Make(0x00E100, cmode);
    Expect(NativeRender_SealDrawBatch(e), "seal E shader change");
    Expect(NativeRender_Stats().pipeStickyReuse == 0, "shader change no sticky");
    Expect(e.nativePipeline != d.nativePipeline, "distinct pipes");

    // Note Flush-side counter API.
    NativeRender_NotePipeSnapGenReuse();
    Expect(NativeRender_Stats().pipeSnapGenReuse == 1, "snap gen reuse note");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a111_pipe_seal_reuse_test OK\n");
    return 0;
}
