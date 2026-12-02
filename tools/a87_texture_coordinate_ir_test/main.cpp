// A87: texgen / dual-tex post-matrix fields lower into NativeShader::TexGen.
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
    vs.components = 1 | (1u << 8);
    vs.numTexGens = 2;
    vs.numColorChans = 1;
    vs.dualTex = 1;
    vs.texMtxInfo[0] = (1u << 1) | (1u << 2) | (0 << 4) | (5 << 7); // stq + abc1 + matrix + tex0
    vs.postMtxInfo[0] = 3u | (1u << 8);                             // base 3*4, normalize
    vs.texMtxInfo[1] = (2 << 4) | (0 << 7);                         // color0 gen
    vs.chan[0] = vs.chan[2] = 0x41;

    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 2;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::Program p{};
    if (!NativeShader::FromGxKeys(vs, ps, p)) return Fail("translate");
    if (!p.vs.texGens[0].projectionStq || !p.vs.texGens[0].inputFormAbc1) return Fail("proj/form");
    if (p.vs.texGens[0].type != NativeShader::TexGenType::Matrix) return Fail("type0");
    if (!p.vs.texGens[0].dualTex || !p.vs.texGens[0].postNormalize) return Fail("dual");
    if (p.vs.texGens[0].postMtxBase != 12) return Fail("post base");
    if (p.vs.texGens[1].type != NativeShader::TexGenType::Color0) return Fail("type1");

    VSKey vs2 = vs;
    vs2.texMtxInfo[0] ^= (1u << 1); // flip stq
    NativeShader::Program q{};
    if (!NativeShader::FromGxKeys(vs2, ps, q)) return Fail("q");
    if (q == p || NativeShader::Hash(q.vs) == NativeShader::Hash(p.vs)) return Fail("texgen hash");

    std::printf("scr_a87_texture_coordinate_ir_test OK\n");
    return 0;
}
