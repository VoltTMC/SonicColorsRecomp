// A87: every semantic IR field that can change generated code flips Hash(Program).
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static VSKey BaseVs()
{
    VSKey k{};
    k.components = 1 | 2 | 8 | (1u << 8);
    k.numTexGens = 1;
    k.numColorChans = 1;
    k.texMtxInfo[0] = (0 << 4) | (5 << 7);
    k.chan[0] = k.chan[2] = 0x41;
    return k;
}

static PSKey BasePs()
{
    PSKey k{};
    k.numTevStages = 1;
    k.numTexGens = 1;
    k.colorComb[0] = 0x00F000;
    k.alphaComb[0] = 0x00F000;
    k.tevOrder[0] = 0x41;
    k.ksel[0] = (12u << 4) | (13u << 9);
    k.alphaFunc = 7 | (7 << 3);
    k.fogType = 0;
    k.pixelFormat = 1;
    return k;
}

int main()
{
    NativeShader::Program base{};
    Expect(NativeShader::FromGxKeys(BaseVs(), BasePs(), base), "base");
    const uint64_t h0 = NativeShader::Hash(base);
    const std::string glsl0 = NativeShader::GeneratePixelGlsl(base);

    struct Mut
    {
        const char* name;
        void (*apply)(VSKey&, PSKey&);
    };
    const Mut muts[] = {
        {"tev colorA", [](VSKey&, PSKey& ps) { ps.colorComb[0] ^= (1u << 12); }},
        {"tev alphaA", [](VSKey&, PSKey& ps) { ps.alphaComb[0] ^= (1u << 13); }},
        {"texmap", [](VSKey&, PSKey& ps) { ps.tevOrder[0] ^= 1u; }},
        {"konst", [](VSKey&, PSKey& ps) { ps.ksel[0] ^= (1u << 4); }},
        {"alphaComp", [](VSKey&, PSKey& ps) { ps.alphaFunc ^= 1u; }},
        {"fog", [](VSKey&, PSKey& ps) { ps.fogType = 4; }},
        {"texgen src", [](VSKey& vs, PSKey&) { vs.texMtxInfo[0] ^= (1u << 7); }},
        {"numStages", [](VSKey&, PSKey& ps) { ps.numTevStages = 2; ps.colorComb[1]=0x00E000; ps.alphaComb[1]=0x00E000; }},
        {"lighting", [](VSKey& vs, PSKey&) { vs.chan[0] ^= 0x2u; }},
        {"schema", nullptr},
    };

    for (const Mut& m : muts)
    {
        if (!m.apply)
        {
            NativeShader::Program p = base;
            p.schemaVersion = 2;
            Expect(NativeShader::Hash(p) != h0, "schema hash");
            continue;
        }
        VSKey vs = BaseVs();
        PSKey ps = BasePs();
        m.apply(vs, ps);
        NativeShader::Program p{};
        Expect(NativeShader::FromGxKeys(vs, ps, p), m.name);
        Expect(p != base, m.name);
        Expect(NativeShader::Hash(p) != h0, m.name);
        // GLSL must diverge for combine / stage-count / fog / alpha (identity fields in generator).
        if (std::strcmp(m.name, "tev colorA") == 0 || std::strcmp(m.name, "fog") == 0 ||
            std::strcmp(m.name, "numStages") == 0 || std::strcmp(m.name, "alphaComp") == 0)
            Expect(NativeShader::GeneratePixelGlsl(p) != glsl0, m.name);
    }

    std::printf("scr_a87_native_shader_fingerprint_completeness_test OK\n");
    return g_fails ? 1 : 0;
}
