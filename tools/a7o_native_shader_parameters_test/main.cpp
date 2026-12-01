// A7o: native shader parameters + GPU UBO layout (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/shadergen.h"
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

static HostVertex MakeVert(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    return v;
}

static GfxDrawBatch MakeGeomBatch()
{
    static HostVertex v[3] = {MakeVert(1), MakeVert(2), MakeVert(3)};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    return b;
}

static void FillSampleConstants(VSConstants& vs, PSConstants& ps)
{
    std::memset(&vs, 0, sizeof(vs));
    std::memset(&ps, 0, sizeof(ps));
    vs.proj[0][0] = 1.5f;
    vs.proj[1][1] = 2.5f;
    vs.proj[2][2] = 3.5f;
    vs.proj[3][3] = 1.0f;
    vs.depth[0] = 0.1f;
    vs.depth[1] = 0.2f;
    vs.depth[2] = -1.0f;
    vs.depth[3] = 1.0f;
    vs.materials[0][0] = 10;
    vs.materials[2][1] = 20;
    vs.pixelOffset[0] = 0.001f;
    ps.colors[0][0] = 100;
    ps.konst[1][2] = 50;
    ps.alphaRef[0] = 128;
    ps.texDim[0][0] = 64;
    ps.texDim[0][1] = 32;
    ps.indTexScale[0][0] = 2;
    ps.indTexMtx[0][0] = 7;
    ps.zBias[1][3] = 999;
    ps.fogF[0] = 0.5f;
    ps.fogI[1] = 3;
    ps.fogColor[0] = 255;
    ps.fogRange[0][0] = 1.0f;
    ps.depthParams[0] = 16777215.0f;
    ps.depthParams[1] = 1000.0f;
}

int main()
{
    NativeShader::ResetParamStats();
    NativeRender_ResetStats();

    Expect(NativeShader::ValidateGpuLayouts(), "gpu layout contract");
    Expect(sizeof(NativeShader::GpuVertexUbo) == sizeof(VSConstants), "vs size");
    Expect(sizeof(NativeShader::GpuFragmentUbo) == sizeof(PSConstants), "ps size");

    VSConstants vs{};
    PSConstants ps{};
    FillSampleConstants(vs, ps);

    // Deterministic conversion
    auto a = NativeShader::FromLegacyConstants(vs, ps);
    auto b = NativeShader::FromLegacyConstants(vs, ps);
    Expect(a == b, "conversion deterministic");
    Expect(a.vertex.projection[0][0] == 1.5f, "proj");
    Expect(a.vertex.depthScale[2] == -1.0f, "flipX");
    Expect(a.fragment.tevColors[0][0] == 100, "tev color");
    Expect(a.fragment.textureSize[0][0] == 64 && a.fragment.textureSize[0][1] == 32, "tex dim");

    // Mutation of legacy structs after conversion does not alter Parameters
    vs.proj[0][0] = 99.0f;
    ps.colors[0][0] = -1;
    Expect(a.vertex.projection[0][0] == 1.5f, "vs mutation isolated");
    Expect(a.fragment.tevColors[0][0] == 100, "ps mutation isolated");

    // Round-trip legacy
    VSConstants vs2{};
    PSConstants ps2{};
    FillSampleConstants(vs, ps);
    a = NativeShader::FromLegacyConstants(vs, ps);
    NativeShader::ToLegacyConstants(a, vs2, ps2);
    Expect(std::memcmp(&vs, &vs2, sizeof(vs)) == 0, "vs roundtrip");
    Expect(std::memcmp(&ps, &ps2, sizeof(ps)) == 0, "ps roundtrip");

    // Serialize matches legacy UBO bytes
    NativeShader::GpuVertexUbo vsGpu{};
    NativeShader::GpuFragmentUbo psGpu{};
    NativeShader::SerializeVertex(a.vertex, vsGpu);
    NativeShader::SerializeFragment(a.fragment, psGpu);
    Expect(std::memcmp(&vsGpu, &vs, sizeof(vs)) == 0, "serialize vs == legacy");
    Expect(std::memcmp(&psGpu, &ps, sizeof(ps)) == 0, "serialize ps == legacy");

    // Different values → different Parameters (not shader identity)
    ps.texDim[0][0] = 128;
    auto c = NativeShader::FromLegacyConstants(vs, ps);
    Expect(a != c, "param value change distinguishes");
    Expect(a.schemaVersion == c.schemaVersion, "schema unchanged");

    // Seal attaches native params; packet carries them (not VSConstants)
    {
        auto batch = MakeGeomBatch();
        FillSampleConstants(batch.vs, batch.ps);
        batch.hasShaderKeys = true;
        std::memset(&batch.vsKey, 0, sizeof(batch.vsKey));
        std::memset(&batch.psKey, 0, sizeof(batch.psKey));
        batch.vsKey.components = 1;
        batch.vsKey.numTexGens = 1;
        batch.psKey.numTevStages = 1;
        batch.psKey.numTexGens = 1;
        batch.psKey.colorComb[0] = 0x123456;

        Expect(NativeRender_SealDrawBatch(batch), "seal batch");
        Expect(batch.hasShaderParams, "hasShaderParams");
        Expect(batch.shaderParams.vertex.projection[0][0] == 1.5f, "sealed proj");

        batch.vs.proj[0][0] = 0.0f; // mutate legacy after seal
        Expect(batch.shaderParams.vertex.projection[0][0] == 1.5f, "sealed params immutable vs legacy");

        NativeDrawPacket pkt{};
        Expect(NativeRender_AssembleDrawPacket(batch, pkt), "assemble");
        Expect(pkt.hasShaderParams, "packet has params");
        Expect(pkt.shaderParams == batch.shaderParams, "packet params match");
        // Packet must not expose VSConstants/PSConstants as execution fields —
        // only shaderParams (compile-time: no pkt.vs member used).
        Expect(pkt.shaderParams.fragment.textureSize[0][0] == 64, "packet tex dim");
    }

    // Dynamic UBO alignment helper: sizes are multiples of 16
    Expect(sizeof(NativeShader::GpuVertexUbo) % 16 == 0, "vs ubo align size");
    Expect(sizeof(NativeShader::GpuFragmentUbo) % 16 == 0, "ps ubo align size");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7o_native_shader_parameters_test: PASS\n");
    return 0;
}
