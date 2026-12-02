// A87: fog mode bits and lighting channel controls lower into native IR.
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
    vs.components = 1 | 2 | 8;
    vs.numTexGens = 0;
    vs.numColorChans = 2;
    // lighting enable + light mask + diffuse clamp + attn spot
    vs.chan[0] = 0x2u | (0x3u << 2) | (2u << 7) | (1u << 9) | (0x1u << 11);
    vs.chan[1] = 0x41;
    vs.chan[2] = 0x41;
    vs.chan[3] = 0x41;

    PSKey ps{};
    ps.numTevStages = 1;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.fogType = 5u | (1u << 3) | (1u << 4); // exp2 + perspective + range
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::Program p{};
    if (!NativeShader::FromGxKeys(vs, ps, p)) return Fail("translate");
    if (!p.vs.color[0].lightingEnable) return Fail("light en");
    if (p.vs.color[0].diffuseMode != 2 || p.vs.color[0].attnMode != 1) return Fail("light modes");
    if (p.ps.fogSel != 5 || !p.ps.fogPerspective || !p.ps.fogRangeAdj) return Fail("fog");

    PSKey ps2 = ps;
    ps2.fogType = 4u | (1u << 3) | (1u << 4); // exp instead of exp2
    NativeShader::Program q{};
    if (!NativeShader::FromGxKeys(vs, ps2, q)) return Fail("q");
    if (q.ps.fogSel == p.ps.fogSel) return Fail("fog sel");
    if (NativeShader::Hash(q) == NativeShader::Hash(p)) return Fail("hash");

    VSKey vs2 = vs;
    vs2.chan[0] ^= 0x2u; // toggle lightingEnable
    NativeShader::Program r{};
    if (!NativeShader::FromGxKeys(vs2, ps, r)) return Fail("r");
    if (r.vs.color[0].lightingEnable == p.vs.color[0].lightingEnable) return Fail("chan");
    if (NativeShader::Hash(r.vs) == NativeShader::Hash(p.vs)) return Fail("vs hash");

    std::printf("scr_a87_fog_lighting_ir_test OK\n");
    return 0;
}
