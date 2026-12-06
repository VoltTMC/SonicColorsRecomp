// A119: interned Program* IR hash reuse; pointer miss recomputes; opt-off always hashes.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>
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

static NativeShader::Program MakeProg(uint32_t tevColor)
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
    ps.colorComb[0] = tevColor;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);
    NativeShader::Program prog{};
    std::string err;
    Expect(NativeShader::FromMaterialSnapshot(snap, prog, &err), "FromMaterialSnapshot");
    return prog;
}

int main()
{
    NativeShader::Program a = MakeProg(0x00F000);
    NativeShader::Program b = MakeProg(0x00E100);
    const NativeShader::Program* pa = NativeShader::Intern(a);
    const NativeShader::Program* pb = NativeShader::Intern(b);
    Expect(pa && pb && pa != pb, "distinct interned programs");

    const uint64_t refVsA = NativeShader::Hash(pa->vs);
    const uint64_t refPsA = NativeShader::Hash(pa->ps);
    const uint64_t refVsB = NativeShader::Hash(pb->vs);
    const uint64_t refPsB = NativeShader::Hash(pb->ps);
    Expect(refVsA != refVsB || refPsA != refPsB, "programs differ in hash");

    NativeShader::IrHashCache cache{};
    uint64_t vs = 0, ps = 0;

    // First resolve = miss; equals reference Hash.
    NativeShader::ResolveVsPsHashes(pa, vs, ps, cache, true);
    Expect(vs == refVsA && ps == refPsA, "first hash == Hash()");
    Expect(cache.misses == 1 && cache.hits == 0, "first miss");

    // Identical Program* → hit; no hash change.
    NativeShader::ResolveVsPsHashes(pa, vs, ps, cache, true);
    Expect(vs == refVsA && ps == refPsA, "reuse hashes");
    Expect(cache.hits == 1 && cache.misses == 1, "second hit");

    // Different Program* → miss + new hashes.
    NativeShader::ResolveVsPsHashes(pb, vs, ps, cache, true);
    Expect(vs == refVsB && ps == refPsB, "b hashes");
    Expect(cache.misses == 2 && cache.hits == 1, "b miss");

    // Back to A → miss (cache held B), then hit.
    NativeShader::ResolveVsPsHashes(pa, vs, ps, cache, true);
    Expect(vs == refVsA && ps == refPsA, "a again");
    Expect(cache.misses == 3, "a remiss");
    NativeShader::ResolveVsPsHashes(pa, vs, ps, cache, true);
    Expect(cache.hits == 2, "a rehit");

    // reuse=false always misses even for same pointer.
    const uint64_t hitsBefore = cache.hits;
    NativeShader::ResolveVsPsHashes(pa, vs, ps, cache, false);
    Expect(cache.hits == hitsBefore && cache.misses == 4, "opt-off forces miss");
    Expect(vs == refVsA && ps == refPsA, "opt-off still correct");

    // nullptr clears cache.
    NativeShader::ResolveVsPsHashes(nullptr, vs, ps, cache, true);
    Expect(cache.prog == nullptr && vs == 0 && ps == 0, "null clears");

    // Same content via second Intern of A returns same pointer → hit after miss.
    const NativeShader::Program* pa2 = NativeShader::Intern(a);
    Expect(pa2 == pa, "Intern identity");
    NativeShader::ResolveVsPsHashes(pa2, vs, ps, cache, true);
    Expect(cache.misses == 5, "after clear first is miss");
    NativeShader::ResolveVsPsHashes(pa2, vs, ps, cache, true);
    Expect(cache.hits == 3, "interned identity hits");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a119_ir_hash_reuse_test OK\n");
    return 0;
}
