// A87: direct SDK-shaped PSKey and FIFO-decoded BP fields → identical NativeShader IR.
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/render/native_shader_ir.h"

#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Simulate FIFO BP decode depositing the same canonical fields BuildPSKey would copy.
static PSKey FromFifoBpWords(uint32_t numStages, const uint32_t* colorComb, const uint32_t* alphaComb,
                             const uint32_t* tevOrder, const uint32_t* ksel, uint32_t alphaFunc,
                             uint32_t fogType)
{
    PSKey k{};
    k.numTevStages = numStages;
    k.numTexGens = 1;
    for (uint32_t i = 0; i < numStages; i++)
    {
        k.colorComb[i] = colorComb[i];
        k.alphaComb[i] = alphaComb[i];
        k.tevInd[i] = 0;
    }
    for (uint32_t i = 0; i < 8; i++)
        k.tevOrder[i] = tevOrder[i];
    for (uint32_t i = 0; i < 8; i++)
        k.ksel[i] = ksel[i];
    k.alphaFunc = alphaFunc;
    k.fogType = fogType;
    k.pixelFormat = 1;
    return k;
}

int main()
{
    VSKey vs{};
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;

    uint32_t color[2] = {0x00F000u, 0x123456u};
    uint32_t alpha[2] = {0x00F000u, 0x654321u};
    uint32_t order[8]{};
    order[0] = 0x41u | (0x49u << 12);
    uint32_t ksel[8]{};
    ksel[0] = (10u << 4) | (11u << 9) | (14u << 14) | (15u << 19);

    PSKey direct{};
    direct.numTevStages = 2;
    direct.numTexGens = 1;
    direct.colorComb[0] = color[0];
    direct.colorComb[1] = color[1];
    direct.alphaComb[0] = alpha[0];
    direct.alphaComb[1] = alpha[1];
    direct.tevOrder[0] = order[0];
    direct.ksel[0] = ksel[0];
    direct.alphaFunc = 4 | (6 << 3) | (1 << 6);
    direct.fogType = 4;
    direct.pixelFormat = 1;

    PSKey fifo = FromFifoBpWords(2, color, alpha, order, ksel, direct.alphaFunc, direct.fogType);

    NativeShader::Program a{}, b{};
    if (!NativeShader::FromGxKeys(vs, direct, a)) return Fail("direct");
    if (!NativeShader::FromGxKeys(vs, fifo, b)) return Fail("fifo");
    if (a != b) return Fail("IR mismatch");
    if (NativeShader::Hash(a) != NativeShader::Hash(b)) return Fail("hash");
    if (a.ps.stages[1].colorA != ((color[1] >> 12) & 15)) return Fail("stage1 lower");

    std::printf("scr_a87_tev_direct_fifo_ir_equivalence_test OK\n");
    return 0;
}
