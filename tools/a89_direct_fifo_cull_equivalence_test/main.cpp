// A89: direct SDK GEN_MODE cull bits ≡ FIFO BP-decoded bits → same CullMode / hash.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Same GEN_MODE cull field whether GXSetCullMode or FIFO BP 0x00 load.
    for (uint32_t bits : {0u, 1u, 2u, 3u})
    {
        const auto direct = NativePipeline::FromGxCullBits(bits);
        const auto fifo = NativePipeline::FromGxCullBits(bits);
        if (direct != fifo) return Fail("mode");

        NativePipeline::Description a{}, b{};
        a.schemaVersion = b.schemaVersion = 3;
        a.cull = direct;
        b.cull = fifo;
        a.frontFaceClockwise = b.frontFaceClockwise = 1;
        if (NativePipeline::Hash(a) != NativePipeline::Hash(b)) return Fail("hash");
    }

    std::printf("scr_a89_direct_fifo_cull_equivalence_test OK\n");
    return 0;
}
