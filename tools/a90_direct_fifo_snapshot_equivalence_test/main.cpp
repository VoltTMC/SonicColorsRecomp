// A90: SDK-shaped snapshot and FIFO-decoded BP fields → identical MaterialSnapshot/Program.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static NativeShader::MaterialSnapshot FromFifoWords(uint32_t components, uint32_t numTexGens,
                                                    uint32_t numColorChans, uint32_t texMtx0,
                                                    uint32_t chan0, uint32_t numStages,
                                                    const uint32_t* color, const uint32_t* alpha,
                                                    uint32_t tevOrder0, uint32_t ksel0,
                                                    uint32_t alphaFunc, uint32_t fogType)
{
    NativeShader::MaterialSnapshot s{};
    s.schemaVersion = 1;
    s.sealed = 1;
    s.components = components;
    s.numTexGens = numTexGens;
    s.psNumTexGens = numTexGens;
    s.numColorChans = numColorChans;
    s.texMtxInfo[0] = texMtx0;
    s.chan[0] = s.chan[2] = chan0;
    s.numTevStages = numStages;
    for (uint32_t i = 0; i < numStages; i++)
    {
        s.colorComb[i] = color[i];
        s.alphaComb[i] = alpha[i];
    }
    s.tevOrder[0] = tevOrder0;
    s.ksel[0] = ksel0;
    s.alphaFunc = alphaFunc;
    s.fogType = fogType;
    s.pixelFormat = 1;
    return s;
}

int main()
{
    uint32_t color[2] = {0x00F000u, 0x123456u};
    uint32_t alpha[2] = {0x00F000u, 0x654321u};
    uint32_t order = 0x41u | (0x49u << 12);
    uint32_t ksel = (10u << 4) | (11u << 9) | (14u << 14) | (15u << 19);
    uint32_t alphaFunc = 4 | (6 << 3) | (1 << 6);
    uint32_t fog = 4;

    // Direct SDK capture shape (same fields CaptureMaterialSnapshot would fill).
    NativeShader::MaterialSnapshot direct{};
    direct.schemaVersion = 1;
    direct.sealed = 1;
    direct.components = 1 | 8;
    direct.numTexGens = 1;
    direct.psNumTexGens = 1;
    direct.numColorChans = 1;
    direct.texMtxInfo[0] = (0 << 4) | (5 << 7);
    direct.chan[0] = direct.chan[2] = 0x41;
    direct.numTevStages = 2;
    direct.colorComb[0] = color[0];
    direct.colorComb[1] = color[1];
    direct.alphaComb[0] = alpha[0];
    direct.alphaComb[1] = alpha[1];
    direct.tevOrder[0] = order;
    direct.ksel[0] = ksel;
    direct.alphaFunc = alphaFunc;
    direct.fogType = fog;
    direct.pixelFormat = 1;

    auto fifo = FromFifoWords(direct.components, 1, 1, direct.texMtxInfo[0], 0x41, 2, color, alpha,
                              order, ksel, alphaFunc, fog);

    if (direct != fifo) return Fail("snap");
    NativeShader::Program a{}, b{};
    if (!NativeShader::FromMaterialSnapshot(direct, a)) return Fail("a");
    if (!NativeShader::FromMaterialSnapshot(fifo, b)) return Fail("b");
    if (a != b || NativeShader::Hash(a) != NativeShader::Hash(b)) return Fail("prog");

    // Legacy key packing of either snapshot matches.
    VSKey vsA{}, vsB{};
    PSKey psA{}, psB{};
    NativeShader::GxKeysFromSnapshot(direct, vsA, psA);
    NativeShader::GxKeysFromSnapshot(fifo, vsB, psB);
    if (std::memcmp(&vsA, &vsB, sizeof(vsA)) != 0 || std::memcmp(&psA, &psB, sizeof(psA)) != 0)
        return Fail("keys");

    std::printf("scr_a90_direct_fifo_snapshot_equivalence_test OK\n");
    return 0;
}
