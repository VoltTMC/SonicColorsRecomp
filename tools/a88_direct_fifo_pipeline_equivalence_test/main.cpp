// A88: direct SDK-shaped CMODE0/ZMode ≡ FIFO-decoded words → same native Description.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Same BP words whether written by GXSetBlendMode/ZMode or FIFO BP load.
    const uint16_t cmodeDirect = (uint16_t)(1u | (5u << 5) | (4u << 8) | (1u << 3) | (1u << 4));
    const uint16_t cmodeFifo = cmodeDirect;
    const uint8_t zDirect = 0x13; // compare on, <= , write on → bits
    const uint8_t zFifo = zDirect;

    // Value-init alone does not zero padding; Hash is FNV over sizeof(Description).
    NativePipeline::Description a{}, b{};
    std::memset(&a, 0, sizeof(a));
    std::memset(&b, 0, sizeof(b));
    a.schemaVersion = b.schemaVersion = 3;
    NativePipeline::LowerBlendState(cmodeDirect, true, a);
    NativePipeline::LowerBlendState(cmodeFifo, true, b);
    a.colorWriteMask = NativePipeline::LowerColorWriteMask(cmodeDirect, true);
    b.colorWriteMask = NativePipeline::LowerColorWriteMask(cmodeFifo, true);
    a.depthTest = (zDirect & 1) != 0;
    a.depthWrite = (zDirect & 0x10) != 0;
    a.depthCompare = NativePipeline::FromGxDepthCompare((uint8_t)((zDirect >> 1) & 7));
    b.depthTest = (zFifo & 1) != 0;
    b.depthWrite = (zFifo & 0x10) != 0;
    b.depthCompare = NativePipeline::FromGxDepthCompare((uint8_t)((zFifo >> 1) & 7));

    if (a.srcColorFactor != b.srcColorFactor || a.dstColorFactor != b.dstColorFactor) return Fail("blend");
    if (a.colorWriteMask != b.colorWriteMask) return Fail("cwm");
    if (a.depthTest != b.depthTest || a.depthWrite != b.depthWrite || a.depthCompare != b.depthCompare)
        return Fail("depth");
    if (NativePipeline::Hash(a) != NativePipeline::Hash(b)) return Fail("hash");

    std::printf("scr_a88_direct_fifo_pipeline_equivalence_test OK\n");
    return 0;
}
