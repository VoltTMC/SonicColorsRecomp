// A90: full TEV stage fields via snapshot match A87 FromGxKeys oracle.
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
    ps.numTevStages = 2;
    ps.numTexGens = 1;
    ps.colorComb[0] = (2u << 12) | (3u << 8) | (4u << 4) | 5u | (1u << 16) | (1u << 18) | (1u << 19) |
                      (2u << 20) | (1u << 22);
    ps.alphaComb[0] = (1u << 13) | (2u << 10) | (3u << 7) | (4u << 4) | 1u | (2u << 2) | (1u << 16) |
                      (1u << 18) | (1u << 19) | (2u << 20) | (1u << 22);
    ps.tevOrder[0] = (3u | (2u << 3) | (1u << 6) | (4u << 7)) | ((1u | (0u << 3) | (1u << 6)) << 12);
    ps.tevInd[0] = 1u | (2u << 2) | (3u << 4) | (1u << 7) | (5u << 9) | (2u << 13) | (3u << 16) |
                   (1u << 20);
    ps.colorComb[1] = 0x123456;
    ps.alphaComb[1] = 0x654321;
    ps.tevInd[1] = 0;
    ps.ksel[0] = (10u << 4) | (11u << 9) | (14u << 14) | (15u << 19);
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::MaterialSnapshot snap{};
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);

    NativeShader::Program a{}, b{};
    if (!NativeShader::FromMaterialSnapshot(snap, a)) return Fail("snap");
    if (!NativeShader::FromGxKeys(vs, ps, b)) return Fail("oracle");
    if (a != b) return Fail("neq");

    const auto& s0 = a.ps.stages[0];
    if (s0.texmap != 3 || s0.texcoord != 2 || !s0.texEnable || s0.rasChannel != 4) return Fail("ord0");
    if (s0.colorA != 2 || s0.konstColorSel != 10 || s0.konstAlphaSel != 11) return Fail("ksel0");
    if (a.ps.stages[1].konstColorSel != 14 || a.ps.stages[1].konstAlphaSel != 15) return Fail("ksel1");

    std::printf("scr_a90_tev_snapshot_oracle_equivalence_test OK\n");
    return 0;
}
