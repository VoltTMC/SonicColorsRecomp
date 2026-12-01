// A7f: native shader IR translation, identity, generation (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/gx/shadergen_glsl.h"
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

static VSKey MakeVs()
{
    VSKey k{};
    k.components = 1 | 2 | 8; // pos/nrm/col0-ish host mask bits
    k.numTexGens = 1;
    k.numColorChans = 1;
    k.dualTex = 0;
    k.texMtxInfo[0] = (0 << 4) | (5 << 7); // matrix, src tex0
    k.chan[0] = 0x41; // mat vtx, no lights (masked)
    k.chan[2] = 0x41;
    return k;
}

static PSKey MakePs()
{
    PSKey k{};
    k.numTevStages = 1;
    k.numTexGens = 1;
    k.numIndStages = 0;
    k.colorComb[0] = 0x00F000; // simple passthrough-ish
    k.alphaComb[0] = 0x00F000;
    k.tevOrder[0] = 0x41; // tex enable, map0, coord0
    k.ksel[0] = 0;
    k.ksel[1] = 0;
    k.alphaFunc = 7 | (7 << 3); // always
    k.pixelFormat = 1;
    return k;
}

int main()
{
    NativeShader::ResetStats();
    NativeRender_ResetStats();

    VSKey vs = MakeVs();
    PSKey ps = MakePs();
    NativeShader::Program a{}, b{};
    Expect(NativeShader::FromGxKeys(vs, ps, a), "translate a");
    Expect(NativeShader::FromGxKeys(vs, ps, b), "translate b");
    // 1 Determinism
    Expect(a == b, "deterministic IR");
    Expect(NativeShader::Hash(a) == NativeShader::Hash(b), "hash stable");

    // 2 GX mutation after translation
    vs.numTexGens = 7;
    ps.numTevStages = 8;
    Expect(a.vs.numTexGens == 1 && a.ps.numTevStages == 1, "IR ignores later GX mutation");

    // 3 Field sensitivity
    VSKey vs2 = MakeVs();
    vs2.numColorChans = 2;
    NativeShader::Program c{};
    Expect(NativeShader::FromGxKeys(vs2, MakePs(), c), "translate c");
    Expect(c != a, "color chan changes IR");

    PSKey ps2 = MakePs();
    ps2.fogType = 4;
    NativeShader::Program d{};
    Expect(NativeShader::FromGxKeys(MakeVs(), ps2, d), "translate fog");
    Expect(d != a && d.ps.fogSel == 4, "fog changes IR");

    // 4 Irrelevant padding: zeroed unused stages stay equal
    NativeShader::Program e{};
    Expect(NativeShader::FromGxKeys(MakeVs(), MakePs(), e), "translate e");
    Expect(e == a, "unused stages canonical");

    // 5/6 Identity sharing + collision safety
    const NativeShader::Program* p1 = NativeShader::Intern(a);
    const NativeShader::Program* p2 = NativeShader::Intern(b);
    Expect(p1 == p2, "shared intern");
    Expect(NativeShader::Stats().cacheHits >= 1, "intern hit");
    const NativeShader::Program* p3 = NativeShader::Intern(c);
    Expect(p3 != p1, "distinct programs distinct pointers");

    // 7 Per-draw params independent (A7d path)
    GfxDrawBatch b1{};
    b1.vsKey = MakeVs();
    b1.psKey = MakePs();
    b1.hasShaderKeys = true;
    b1.indexCount = 3;
    static uint32_t idx[3] = {0, 1, 2};
    static HostVertex verts[3]{};
    b1.indices = idx;
    b1.verts = verts;
    b1.vertCount = 3;
    b1.vertStride = (uint32_t)sizeof(HostVertex);
    b1.ps.fogF[0] = 0.1f;
    GfxDrawBatch b2 = b1;
    b2.ps.fogF[0] = 0.9f;
    Expect(NativeRender_SealDrawBatch(b1), "seal b1");
    Expect(NativeRender_SealDrawBatch(b2), "seal b2");
    Expect(b1.nativeShader && b2.nativeShader && b1.nativeShader == b2.nativeShader, "shared IR");
    Expect(b1.ps.fogF[0] == 0.1f && b2.ps.fogF[0] == 0.9f, "independent params");

    // 8 Texture refs: IR has texmap indices, not guest VAs
    Expect(b1.nativeShader->ps.stages[0].texmap < 8, "host texmap index");

    // 9 No GX globals needed for generation
    std::string glslVs = NativeShader::GenerateVertexGlsl(*b1.nativeShader);
    std::string glslPs = NativeShader::GeneratePixelGlsl(*b1.nativeShader);
    Expect(!glslVs.empty() && glslVs.find("#version 450") != std::string::npos, "VS glsl");
    Expect(!glslPs.empty() && glslPs.find("sampleTex") != std::string::npos, "PS glsl");

    // 10 Equivalent keys → equivalent GLSL via wrappers
    std::string wVs = GenerateVertexShaderGLSL(MakeVs());
    std::string wPs = GeneratePixelShaderGLSL(MakePs());
    Expect(wVs == glslVs, "wrapper VS matches IR path");
    Expect(wPs == glslPs, "wrapper PS matches IR path");

    // 11 Unsupported / invalid counts fail
    VSKey bad = MakeVs();
    bad.numTexGens = 99;
    NativeShader::Program badOut{};
    std::string err;
    Expect(!NativeShader::FromGxKeys(bad, MakePs(), badOut, &err), "bad counts fail");
    Expect(NativeShader::Stats().fails >= 1, "fail counted");

    // 12 Cache lifetime: interned pointer remains equal after more interns
    Expect(NativeShader::Intern(a) == p1, "intern stable");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7f_native_shader_ir_test OK\n");
    return 0;
}
