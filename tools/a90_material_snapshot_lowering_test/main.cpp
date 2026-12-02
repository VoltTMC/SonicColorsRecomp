// A90: MaterialSnapshot → Program equals FromGxKeys oracle for identical semantics.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static void FillBase(VSKey& vs, PSKey& ps)
{
    vs = {};
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;
    ps = {};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;
}

int main()
{
    VSKey vs{};
    PSKey ps{};
    FillBase(vs, ps);

    NativeShader::MaterialSnapshot snap{};
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);
    if (!snap.sealed) return Fail("sealed");

    NativeShader::Program direct{}, oracle{};
    if (!NativeShader::FromMaterialSnapshot(snap, direct)) return Fail("direct");
    if (!NativeShader::FromGxKeys(vs, ps, oracle)) return Fail("oracle");
    if (direct != oracle) return Fail("mismatch");
    if (NativeShader::Hash(direct) != NativeShader::Hash(oracle)) return Fail("hash");

    // Round-trip snapshot ↔ keys preserves Program identity.
    VSKey vs2{};
    PSKey ps2{};
    NativeShader::GxKeysFromSnapshot(snap, vs2, ps2);
    NativeShader::Program rt{};
    if (!NativeShader::FromGxKeys(vs2, ps2, rt)) return Fail("rt");
    if (rt != direct) return Fail("roundtrip");

    std::printf("scr_a90_material_snapshot_lowering_test OK\n");
    return 0;
}
