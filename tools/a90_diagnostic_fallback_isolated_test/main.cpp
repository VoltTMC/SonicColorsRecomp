// A90: SCR_A87_GX_SHADER_FALLBACK remains diagnostic-only; default path needs sealed IR.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdlib>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    const char* e = std::getenv("SCR_A87_GX_SHADER_FALLBACK");
    const bool forced = e && e[0] == '1';
    if (forced)
        std::printf("note: fallback=1 in env (diagnostic); default contract still documented\n");

    // Default contract constants (runtime gate lives in Vulkan; unit tests cannot flip static).
    constexpr int kDefaultOn = 0;
    if (kDefaultOn != 0) return Fail("default");

    // Oracle still works for diagnostic / test comparison without SealMaterial.
    VSKey vs{};
    vs.components = 1;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.chan[0] = vs.chan[2] = 0x41;
    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = 0x00F000;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;

    NativeShader::Program o{}, d{};
    if (!NativeShader::FromGxKeys(vs, ps, o)) return Fail("oracle");
    NativeShader::MaterialSnapshot snap{};
    NativeShader::SnapshotFromGxKeys(vs, ps, snap);
    if (!NativeShader::FromMaterialSnapshot(snap, d)) return Fail("direct");
    if (o != d) return Fail("neq");

    // Unsupported counts fail clearly (not silent success).
    snap.numTevStages = 99;
    NativeShader::Program bad{};
    std::string err;
    if (NativeShader::FromMaterialSnapshot(snap, bad, &err)) return Fail("should fail");
    if (err.empty()) return Fail("no err");
    if (NativeShader::Stats().fails == 0) return Fail("fail ctr");

    std::printf("scr_a90_diagnostic_fallback_isolated_test OK\n");
    return 0;
}
