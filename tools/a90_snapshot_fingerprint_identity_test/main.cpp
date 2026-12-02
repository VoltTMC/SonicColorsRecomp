// A90: equivalent snapshots → same Program/hash; each semantic field flips identity.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static NativeShader::MaterialSnapshot Base()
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
    ps.ksel[0] = (10u << 4) | (11u << 9);
    ps.alphaFunc = 7 | (7 << 3);
    ps.fogType = 0;
    ps.pixelFormat = 1;
    NativeShader::MaterialSnapshot s{};
    NativeShader::SnapshotFromGxKeys(vs, ps, s);
    return s;
}

static bool ProgEq(const NativeShader::MaterialSnapshot& a, const NativeShader::MaterialSnapshot& b)
{
    NativeShader::Program pa{}, pb{};
    if (!NativeShader::FromMaterialSnapshot(a, pa)) return false;
    if (!NativeShader::FromMaterialSnapshot(b, pb)) return false;
    return pa == pb && NativeShader::Hash(pa) == NativeShader::Hash(pb);
}

int main()
{
    auto a = Base();
    auto b = Base();
    if (!ProgEq(a, b)) return Fail("equal");
    if (NativeShader::Hash(a) != NativeShader::Hash(b)) return Fail("snap hash");

    struct Mut
    {
        const char* name;
        void (*fn)(NativeShader::MaterialSnapshot&);
    };
    Mut muts[] = {
        {"tev", [](NativeShader::MaterialSnapshot& s) { s.colorComb[0] ^= 1u << 12; }},
        {"texgen", [](NativeShader::MaterialSnapshot& s) { s.texMtxInfo[0] ^= 1u << 1; }},
        {"ksel", [](NativeShader::MaterialSnapshot& s) { s.ksel[0] ^= 1u << 4; }},
        {"alpha", [](NativeShader::MaterialSnapshot& s) { s.alphaFunc ^= 1u; }},
        {"fog", [](NativeShader::MaterialSnapshot& s) { s.fogType = 4; }},
        {"light", [](NativeShader::MaterialSnapshot& s) { s.chan[0] ^= 2u; }},
        {"chan", [](NativeShader::MaterialSnapshot& s) { s.numColorChans = 2; }},
        {"stages", [](NativeShader::MaterialSnapshot& s) { s.numTevStages = 2; s.colorComb[1] = 1; }},
    };
    for (const auto& m : muts)
    {
        auto c = Base();
        m.fn(c);
        if (ProgEq(a, c)) return Fail(m.name);
    }

    // Intern: identical Programs share pointer.
    NativeShader::Program p1{}, p2{};
    if (!NativeShader::FromMaterialSnapshot(a, p1) || !NativeShader::FromMaterialSnapshot(b, p2))
        return Fail("lower");
    const auto* i1 = NativeShader::Intern(p1);
    const auto* i2 = NativeShader::Intern(p2);
    if (i1 != i2) return Fail("intern");

    std::printf("scr_a90_snapshot_fingerprint_identity_test OK\n");
    return 0;
}
