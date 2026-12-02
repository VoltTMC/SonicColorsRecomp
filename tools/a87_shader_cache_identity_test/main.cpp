// A87: Intern / module-cache identity uses NativeShader hashes; one-field diffs miss.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <unordered_map>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    NativeShader::ResetStats();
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

    NativeShader::Program a{}, b{};
    if (!NativeShader::FromGxKeys(vs, ps, a)) return Fail("a");
    if (!NativeShader::FromGxKeys(vs, ps, b)) return Fail("b");
    const NativeShader::Program* p1 = NativeShader::Intern(a);
    const NativeShader::Program* p2 = NativeShader::Intern(b);
    if (p1 != p2) return Fail("share");

    // Simulate Vulkan module cache keyed by IR component hashes.
    std::unordered_map<uint64_t, int> vsCache, psCache;
    vsCache[NativeShader::Hash(p1->vs)] = 1;
    psCache[NativeShader::Hash(p1->ps)] = 1;

    PSKey ps2 = ps;
    ps2.ksel[0] = (1u << 4);
    NativeShader::Program c{};
    if (!NativeShader::FromGxKeys(vs, ps2, c)) return Fail("c");
    const NativeShader::Program* p3 = NativeShader::Intern(c);
    if (p3 == p1) return Fail("distinct");
    if (vsCache.count(NativeShader::Hash(p3->vs)) != 1) return Fail("vs reuse");
    if (psCache.count(NativeShader::Hash(p3->ps)) != 0) return Fail("ps must miss");
    if (NativeShader::Hash(*p3) == NativeShader::Hash(*p1)) return Fail("prog hash");

    std::printf("scr_a87_shader_cache_identity_test OK\n");
    return 0;
}
