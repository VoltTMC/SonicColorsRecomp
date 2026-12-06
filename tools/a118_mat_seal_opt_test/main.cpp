// A118: bulk FromLegacyConstants + last-slot match; miss reasons; A110–A114 preserved.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_shader_ir.h"
#include "../../runtime/render/native_shader_parameters.h"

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

static GfxDrawBatch MakeFlushStyle(uint32_t colorComb, float vs0, float vpX)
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
    b.hasShaderParams = false;
    b.vs.proj[0][0] = vs0;
    b.ps.colors[0][0] = (int32_t)(vs0 * 100.0f);
    b.viewport.x = vpX;
    b.viewport.w = 640;
    b.viewport.h = 480;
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
    // Bulk memcpy path must match field-wise reference.
    {
        VSConstants vs{};
        PSConstants ps{};
        vs.proj[0][0] = 1.25f;
        vs.depth[0] = 0.5f;
        vs.materials[0][0] = 42;
        vs.pixelOffset[1] = 0.1f;
        ps.colors[0][0] = 7;
        ps.fogF[0] = 3.0f;
        ps.depthParams[1] = 9.0f;
        NativeShader::Parameters field = NativeShader::FromLegacyConstants(vs, ps);
        NativeShader::Parameters bulk{};
        NativeShader::FromLegacyConstantsInto(vs, ps, bulk, true);
        Expect(field == bulk, "bulk FromLegacyConstantsInto == field-wise");
        Expect(NativeShader::ValidateGpuLayouts(), "gpu layouts");
    }

    NativeRender_ResetStats();
    NativeShader::ResetStats();

    GfxDrawBatch a = MakeFlushStyle(0x00F000, 1.0f, 0.0f);
    Expect(NativeRender_SealDrawBatch(a), "first seal");
    Expect(a.hasShaderParams && a.nativeShader, "params+program");
    Expect(NativeRender_Stats().matParamBulkCopy >= 1, "bulk param on miss");
    Expect(NativeRender_Stats().matMatchLastFirst >= 1, "last-slot-first");
    const NativeShader::Parameters paramsA = a.shaderParams;
    const NativeShader::Program* progA = a.nativeShader;

    // Identical → matAlready (A110/A114).
    GfxDrawBatch b = MakeFlushStyle(0x00F000, 1.0f, 0.0f);
    Expect(NativeRender_SealDrawBatch(b), "identical");
    Expect(NativeRender_Stats().matAlreadySealed >= 1, "matAlready");
    Expect(b.shaderParams == paramsA && b.nativeShader == progA, "restored");

    // vs/ps change → miss classified vs/ps; A112 IR reuse; new params via bulk; paramSkip.
    const uint64_t missVsBefore = NativeRender_Stats().matMissVsPs;
    const uint64_t sealsBefore = NativeRender_Stats().matSeals;
    const uint64_t skipBefore = NativeRender_Stats().matParamReuseSkip;
    GfxDrawBatch c = MakeFlushStyle(0x00F000, 2.0f, 0.0f);
    Expect(NativeRender_SealDrawBatch(c), "vs change");
    Expect(NativeRender_Stats().matSeals > sealsBefore, "full reseal");
    Expect(NativeRender_Stats().matMissVsPs > missVsBefore, "missVsPs");
    Expect(NativeRender_Stats().matParamReuseSkip > skipBefore, "paramSkip on MissVsPs");
    Expect(c.nativeShader == progA, "A112 IR reuse");
    Expect(c.shaderParams != paramsA, "params updated");
    Expect(NativeRender_Stats().matIrReuse >= 1 || NativeRender_Stats().matIdStickyReuse >= 1,
           "A112/A114 sticky paths");
    const NativeShader::Parameters paramsC = c.shaderParams;

    // Viewport (raster) change with same vs/ps as last miss → last-slot param reuse.
    const uint64_t missRBefore = NativeRender_Stats().matMissRaster;
    const uint64_t paramReuseBefore = NativeRender_Stats().matParamReuse;
    GfxDrawBatch d = MakeFlushStyle(0x00F000, 2.0f, 8.0f);
    Expect(NativeRender_SealDrawBatch(d), "viewport");
    Expect(NativeRender_Stats().matMissRaster > missRBefore || NativeRender_Stats().matMissVsPs >= 1,
           "raster or vsps miss recorded");
    Expect(d.nativeShader == progA, "same program after raster miss");
    Expect(d.shaderParams == paramsC, "params reused on raster-only miss");
    Expect(NativeRender_Stats().matParamReuse > paramReuseBefore, "matParamReuse on raster miss");

    // Shader identity change.
    GfxDrawBatch e = MakeFlushStyle(0x00E100, 2.0f, 8.0f);
    Expect(NativeRender_SealDrawBatch(e), "snap change");
    Expect(e.nativeShader != progA, "new program");

    // Cold: empty batch still ok.
    GfxDrawBatch empty{};
    empty.indexCount = 0;
    Expect(NativeRender_SealDrawBatch(empty), "empty");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a118_mat_seal_opt_test OK\n");
    return 0;
}
