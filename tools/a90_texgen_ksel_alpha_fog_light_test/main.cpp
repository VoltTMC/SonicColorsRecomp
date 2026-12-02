// A90: texgen, KSEL/swap, alpha compare, fog, lighting via MaterialSnapshot.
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
    vs.numTexGens = 2;
    vs.dualTex = 1;
    vs.numColorChans = 1;
    // projection STQ, form ABC1, matrix, src row 5
    vs.texMtxInfo[0] = (1u << 1) | (1u << 2) | (0u << 4) | (5u << 7);
    vs.postMtxInfo[0] = 3u | (1u << 8); // base*4=12, postNormalize
    vs.texMtxInfo[1] = (2u << 4);       // Color0 texgen
    // lighting enable + light mask bits
    vs.chan[0] = 0x02 | (0x3u << 2) | (1u << 7) | (2u << 9); // light, mask, diffuse clamp, attn spot
    vs.chan[2] = 0x41;

    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 2;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    // swap table 0 via ksel words 0/1 (rg/ba)
    ps.ksel[0] = (1u) | (2u << 2) | (10u << 4) | (11u << 9); // R=1 G=2 + konst
    ps.ksel[1] = (0u) | (3u << 2);
    ps.alphaFunc = 4 | (6 << 3) | (1 << 6); // comps + AND
    ps.fogType = 4 | (1 << 3) | (1 << 4);   // exp + persp + range
    ps.pixelFormat = 1;

    NativeShader::MaterialSnapshot snap{};
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);

    NativeShader::Program p{}, o{};
    if (!NativeShader::FromMaterialSnapshot(snap, p)) return Fail("direct");
    if (!NativeShader::FromGxKeys(vs, ps, o)) return Fail("oracle");
    if (p != o) return Fail("neq");

    if (p.vs.texGens[0].projectionStq != true) return Fail("proj");
    if (p.vs.texGens[0].postMtxBase != 12 || !p.vs.texGens[0].postNormalize) return Fail("dual");
    if (p.vs.texGens[1].type != NativeShader::TexGenType::Color0) return Fail("tg1");
    if (!p.vs.color[0].lightingEnable || p.vs.color[0].diffuseMode != 1) return Fail("light");
    if (p.ps.swap[0][0] != 1 || p.ps.swap[0][1] != 2 || p.ps.swap[0][3] != 3) return Fail("swap");
    if (p.ps.alphaComp0 != 4 || p.ps.alphaComp1 != 6 || p.ps.alphaLogic != 1) return Fail("alpha");
    if (p.ps.fogSel != 4 || !p.ps.fogPerspective || !p.ps.fogRangeAdj) return Fail("fog");
    if (p.ps.stages[0].konstColorSel != 10 || p.ps.stages[0].konstAlphaSel != 11) return Fail("ksel");

    std::printf("scr_a90_texgen_ksel_alpha_fog_light_test OK\n");
    return 0;
}
