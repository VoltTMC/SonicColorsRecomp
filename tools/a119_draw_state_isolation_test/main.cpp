// A119: ResolveVsPsHashes does not corrupt hashes across distinct interned programs.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <string>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static const NativeShader::Program* InternFrom(uint32_t color)
{
    NativeShader::MaterialSnapshot snap{};
    VSKey vs{};
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;
    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = color;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);
    NativeShader::Program prog{};
    std::string err;
    Expect(NativeShader::FromMaterialSnapshot(snap, prog, &err), "snap");
    return NativeShader::Intern(prog);
}

int main()
{
    const NativeShader::Program* a = InternFrom(0x00F000);
    const NativeShader::Program* b = InternFrom(0x00E100);
    Expect(a && b && a != b, "distinct");

    NativeShader::IrHashCache cache{};
    uint64_t vsA = 0, psA = 0, vsB = 0, psB = 0;
    NativeShader::ResolveVsPsHashes(a, vsA, psA, cache, true);
    NativeShader::ResolveVsPsHashes(b, vsB, psB, cache, true);
    Expect(vsA != vsB || psA != psB, "isolated hashes");
    Expect(NativeShader::Hash(a->vs) == vsA && NativeShader::Hash(a->ps) == psA, "a ref");
    Expect(NativeShader::Hash(b->vs) == vsB && NativeShader::Hash(b->ps) == psB, "b ref");

    // Alternating draws keep correct hashes.
    for (int i = 0; i < 8; i++)
    {
        uint64_t vs = 0, ps = 0;
        const NativeShader::Program* p = (i & 1) ? b : a;
        NativeShader::ResolveVsPsHashes(p, vs, ps, cache, true);
        Expect(vs == NativeShader::Hash(p->vs) && ps == NativeShader::Hash(p->ps), "alt");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a119_draw_state_isolation_test OK\n");
    return 0;
}
