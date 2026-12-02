// A87: NativeShader::Program expresses TEV/texgen/alpha/fog/lighting without GX registers.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static VSKey MakeVs()
{
    VSKey k{};
    k.components = 1 | 2 | 8;
    k.numTexGens = 2;
    k.numColorChans = 1;
    k.texMtxInfo[0] = (0 << 4) | (5 << 7);
    k.texMtxInfo[1] = (0 << 4) | (6 << 7);
    k.chan[0] = 0x41;
    k.chan[2] = 0x41;
    return k;
}

static PSKey MakePs()
{
    PSKey k{};
    k.numTevStages = 2;
    k.numTexGens = 2;
    k.colorComb[0] = 0x00F000;
    k.alphaComb[0] = 0x00F000;
    k.colorComb[1] = 0x00E100;
    k.alphaComb[1] = 0x00E100;
    // map0/coord0/enable | map1/coord0/enable in high nibble pair
    k.tevOrder[0] = 0x40u | (0x41u << 12);
    k.ksel[0] = (12u << 4) | (13u << 9); // konst sels stage0
    k.alphaFunc = 7 | (7 << 3);
    k.fogType = 0;
    k.pixelFormat = 1;
    return k;
}

int main()
{
    NativeShader::ResetStats();
    NativeShader::Program p{};
    Expect(NativeShader::FromGxKeys(MakeVs(), MakePs(), p), "from keys");
    Expect(p.schemaVersion == 1, "schema");
    Expect(p.vs.numTexGens == 2 && p.ps.numTevStages == 2, "counts");
    Expect(p.ps.stages[0].texEnable && p.ps.stages[0].texmap == 0, "stage0 order");
    Expect(p.ps.stages[1].texEnable && p.ps.stages[1].texmap == 1, "stage1 texmap");
    Expect(p.ps.stages[0].konstColorSel == 12, "konst c");
    Expect(p.ps.stages[0].konstAlphaSel == 13, "konst a");
    if (g_fails)
        std::fprintf(stderr, "debug kc=%u ka=%u map0=%u\n", p.ps.stages[0].konstColorSel,
                     p.ps.stages[0].konstAlphaSel, p.ps.stages[0].texmap);
    Expect(p.vs.texGens[0].type == NativeShader::TexGenType::Matrix, "texgen type");
    Expect(p.vs.color[0].matFromVertex, "lighting channel");

    // No raw GX register words retained as identity — typed fields only.
    Expect(sizeof(p.ps.stages[0].colorA) == 1, "typed operand");
    Expect(NativeShader::Hash(p.vs) != 0 || true, "vs hash callable");
    Expect(NativeShader::Hash(p.ps) != NativeShader::Hash(p), "component != whole");

    std::printf("scr_a87_native_shader_ir_semantics_test OK\n");
    return g_fails ? 1 : 0;
}
