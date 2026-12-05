// A110: MaterialIsSealed hits when Flush-style batches omit hasShaderParams.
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

static GfxDrawBatch MakeFlushStyle(uint32_t colorComb, float vs0)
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
    b.hasShaderParams = false; // Flush never pre-fills Parameters
    b.vs.proj[0][0] = vs0;
    b.ps.colors[0][0] = (int32_t)(vs0 * 100.0f);
    b.pixelFormat = 1;
    b.colorWriteMask = 0xF;
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, b.pipelineSnap);
    b.cull = GfxCull::Back;
    b.blendMode = b.pipelineSnap.blendEnable ? (uint16_t)(1u | (5u << 5) | (4u << 8)) : 0;
    b.depthTest = b.pipelineSnap.depthTest != 0;
    b.depthWrite = b.pipelineSnap.depthWrite != 0;
    b.depthCompare = static_cast<uint8_t>(b.pipelineSnap.depthCompare);
    b.blendEnable = b.pipelineSnap.blendEnable != 0;
    return b;
}

int main()
{
    // Default-on SCR_A110_MAT_SEAL_REUSE (no setenv — MinGW lacks POSIX setenv).
    NativeRender_ResetStats();
    NativeShader::ResetStats();

    GfxDrawBatch a = MakeFlushStyle(0x00F000, 1.0f);
    Expect(NativeRender_SealDrawBatch(a), "first seal");
    Expect(a.hasShaderParams, "first seal fills params");
    Expect(NativeRender_Stats().matSeals == 1, "first mat seal");
    Expect(NativeRender_Stats().matAlreadySealed == 0, "no reuse yet");
    Expect(NativeRender_Stats().paramSeals == 1, "first param seal");
    const NativeShader::Parameters paramsA = a.shaderParams;
    const NativeShader::Program* progA = a.nativeShader;

    // Identical Flush-style batch: sealed materialSnap + vs/ps, no shaderParams.
    GfxDrawBatch b = MakeFlushStyle(0x00F000, 1.0f);
    Expect(!b.hasShaderParams, "flush-style omit params");
    Expect(NativeRender_SealDrawBatch(b), "reuse seal");
    Expect(NativeRender_Stats().matSeals == 1, "no second full seal");
    Expect(NativeRender_Stats().matAlreadySealed == 1, "matAlready counted");
    Expect(NativeRender_Stats().paramSeals == 1, "FromLegacyConstants skipped");
    Expect(b.nativeShader == progA, "shader pointer refreshed from slot");
    Expect(b.hasShaderParams, "ApplyMaterialSlot restored params");
    Expect(b.shaderParams == paramsA, "params match first seal");

    // Changed vs constants → must reseal.
    GfxDrawBatch c = MakeFlushStyle(0x00F000, 2.0f);
    Expect(NativeRender_SealDrawBatch(c), "changed vs seal");
    Expect(NativeRender_Stats().matSeals == 2, "vs change reseals");
    Expect(NativeRender_Stats().paramSeals == 2, "new param seal");
    Expect(c.shaderParams != paramsA, "params differ after vs change");

    // Changed material identity → reseal.
    GfxDrawBatch d = MakeFlushStyle(0x00E100, 2.0f);
    Expect(NativeRender_SealDrawBatch(d), "changed mat seal");
    Expect(NativeRender_Stats().matSeals == 3, "mat change reseals");
    Expect(d.nativeShader != progA, "distinct program");

    // Consecutive isolation: owned params from earlier seal remain distinct.
    Expect(paramsA != c.shaderParams, "owned A vs C");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a110_mat_seal_reuse_test OK\n");
    return 0;
}
