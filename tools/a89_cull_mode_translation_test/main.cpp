// A89: GX GEN_MODE cull bits → host CullMode.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    using CM = NativePipeline::CullMode;
    if (NativePipeline::FromGxCullBits(0) != CM::None) return Fail("0");
    if (NativePipeline::FromGxCullBits(1) != CM::Back) return Fail("1 back");
    if (NativePipeline::FromGxCullBits(2) != CM::Front) return Fail("2 front");
    // cull-all: Flush early-outs; seal path must not invent FrontAndBack
    if (NativePipeline::FromGxCullBits(3) != CM::None) return Fail("3 none");
    if (NativePipeline::FromGxCullBits(99) != CM::None) return Fail("oob");

    if (NativePipeline::FromGfxCull(0) != CM::None) return Fail("gfx none");
    if (NativePipeline::FromGfxCull(1) != CM::Front) return Fail("gfx front");
    if (NativePipeline::FromGfxCull(2) != CM::Back) return Fail("gfx back");

    // Flush path: GX bits → GfxCull → FromGfxCull equals FromGxCullBits
    if (NativePipeline::FromGfxCull(2) != NativePipeline::FromGxCullBits(1)) return Fail("gx1");
    if (NativePipeline::FromGfxCull(1) != NativePipeline::FromGxCullBits(2)) return Fail("gx2");

    std::printf("scr_a89_cull_mode_translation_test OK\n");
    return 0;
}
