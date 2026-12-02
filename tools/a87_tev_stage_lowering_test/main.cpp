// A87: TEV combine/order/ind fields lower into typed TevStage operands.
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
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = 0;
    vs.chan[0] = vs.chan[2] = 0x41;

    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    // color: A=2 B=3 C=4 D=5, bias=1 op=1 clamp=1 scale=2 dest=1
    ps.colorComb[0] = (2u << 12) | (3u << 8) | (4u << 4) | 5u | (1u << 16) | (1u << 18) | (1u << 19) |
                      (2u << 20) | (1u << 22);
    // alpha: A=1 B=2 C=3 D=4, rasSwap=1 texSwap=2, bias/op/clamp/scale/dest
    ps.alphaComb[0] = (1u << 13) | (2u << 10) | (3u << 7) | (4u << 4) | 1u | (2u << 2) | (1u << 16) |
                      (1u << 18) | (1u << 19) | (2u << 20) | (1u << 22);
    ps.tevOrder[0] = 3u | (2u << 3) | (1u << 6) | (4u << 7); // map3, coord2, enable, ras4
    ps.tevInd[0] = 1u | (2u << 2) | (3u << 4) | (1u << 7) | (5u << 9) | (2u << 13) | (3u << 16) |
                   (1u << 20);
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::Program p{};
    if (!NativeShader::FromGxKeys(vs, ps, p)) return Fail("translate");
    const auto& s = p.ps.stages[0];
    if (s.texmap != 3 || s.texcoord != 2 || !s.texEnable || s.rasChannel != 4) return Fail("order");
    if (s.colorA != 2 || s.colorB != 3 || s.colorC != 4 || s.colorD != 5) return Fail("color ops");
    if (s.colorBias != 1 || s.colorOp != 1 || s.colorClamp != 1 || s.colorScale != 2 || s.colorDest != 1)
        return Fail("color ctrl");
    if (s.alphaA != 1 || s.alphaB != 2 || s.alphaC != 3 || s.alphaD != 4) return Fail("alpha ops");
    if (s.rasSwap != 1 || s.texSwap != 2) return Fail("swap");
    if (s.indBt != 1 || s.indFmt != 2 || s.indBias != 3 || !s.indAddPrev) return Fail("ind");

    // Single operand change must change IR identity.
    PSKey ps2 = ps;
    ps2.colorComb[0] ^= (1u << 12); // flip colorA low bit field
    NativeShader::Program q{};
    if (!NativeShader::FromGxKeys(vs, ps2, q)) return Fail("translate2");
    if (q == p) return Fail("operand change invisible");
    if (NativeShader::Hash(q.ps) == NativeShader::Hash(p.ps)) return Fail("ps hash");

    std::printf("scr_a87_tev_stage_lowering_test OK\n");
    return 0;
}
