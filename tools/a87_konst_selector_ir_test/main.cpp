// A87: KSEL konst colour/alpha selectors are first-class TevStage fields.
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
    vs.chan[0] = vs.chan[2] = 0x41;

    PSKey ps{};
    ps.numTevStages = 2;
    ps.numTexGens = 1;
    ps.colorComb[0] = ps.colorComb[1] = 0x00F000;
    ps.alphaComb[0] = ps.alphaComb[1] = 0x00F000;
    ps.tevOrder[0] = 0x41 | (0x41 << 12);
    // stage0: kc=16 ka=17; stage1: kc=18 ka=19 (odd half of ksel[0])
    ps.ksel[0] = (16u << 4) | (17u << 9) | (18u << 14) | (19u << 19);
    // swap table nibbles in ksel[1] etc. left 0
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::Program p{};
    if (!NativeShader::FromGxKeys(vs, ps, p)) return Fail("translate");
    if (p.ps.stages[0].konstColorSel != 16 || p.ps.stages[0].konstAlphaSel != 17) return Fail("s0");
    if (p.ps.stages[1].konstColorSel != 18 || p.ps.stages[1].konstAlphaSel != 19) return Fail("s1");

    PSKey ps2 = ps;
    ps2.ksel[0] ^= (1u << 4); // flip one bit of stage0 konstColorSel
    NativeShader::Program q{};
    if (!NativeShader::FromGxKeys(vs, ps2, q)) return Fail("q");
    if (q.ps.stages[0].konstColorSel == p.ps.stages[0].konstColorSel) return Fail("sel same");
    if (NativeShader::Hash(q) == NativeShader::Hash(p)) return Fail("hash");

    std::printf("scr_a87_konst_selector_ir_test OK\n");
    return 0;
}
