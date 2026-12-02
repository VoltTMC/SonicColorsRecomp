// A87: alpha compare/logic lower into PixelProgram (refs stay in parameters).
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    VSKey vs{};
    vs.components = 1;
    vs.numTexGens = 0;
    vs.numColorChans = 1;
    vs.chan[0] = vs.chan[2] = 0x41;

    PSKey ps{};
    ps.numTevStages = 1;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.alphaFunc = 4u | (6u << 3) | (2u << 6); // GEQUAL / LEQUAL / AND
    ps.pixelFormat = 1;

    NativeShader::Program p{};
    if (!NativeShader::FromGxKeys(vs, ps, p)) return Fail("translate");
    if (p.ps.alphaComp0 != 4 || p.ps.alphaComp1 != 6 || p.ps.alphaLogic != 2) return Fail("alpha");

    PSKey ps2 = ps;
    ps2.alphaFunc = 4u | (6u << 3) | (1u << 6); // OR instead of AND
    NativeShader::Program q{};
    if (!NativeShader::FromGxKeys(vs, ps2, q)) return Fail("q");
    if (q == p) return Fail("logic invisible");
    if (NativeShader::Hash(q.ps) == NativeShader::Hash(p.ps)) return Fail("hash");

    std::printf("scr_a87_alpha_compare_ir_test OK\n");
    return 0;
}
