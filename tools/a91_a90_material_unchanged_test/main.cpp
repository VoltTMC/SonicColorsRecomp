// A91: A90 MaterialSnapshot → Program path unchanged (oracle equivalence).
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
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;
    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::MaterialSnapshot snap{};
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);
    NativeShader::Program a{}, b{};
    if (!NativeShader::FromMaterialSnapshot(snap, a)) return Fail("direct");
    if (!NativeShader::FromGxKeys(vs, ps, b)) return Fail("oracle");
    if (a != b || NativeShader::Hash(a) != NativeShader::Hash(b)) return Fail("neq");

    std::printf("scr_a91_a90_material_unchanged_test OK\n");
    return 0;
}
