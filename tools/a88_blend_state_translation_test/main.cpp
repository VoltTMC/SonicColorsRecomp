// A88: GX CMODE0 blend bits → host BlendFactor / BlendOp.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    NativePipeline::Description d{};
    // enable | src=SRC_ALPHA(4)<<8 | dst=INV_SRC_ALPHA(5)<<5
    const uint16_t cmode = (uint16_t)(1u | (5u << 5) | (4u << 8));
    NativePipeline::LowerBlendState(cmode, true, d);
    if (!d.blendEnable) return Fail("en");
    if (d.srcColorFactor != NativePipeline::BlendFactor::SrcAlpha) return Fail("src");
    if (d.dstColorFactor != NativePipeline::BlendFactor::OneMinusSrcAlpha) return Fail("dst");
    if (d.srcAlphaFactor != NativePipeline::BlendFactor::SrcAlpha) return Fail("srcA");
    if (d.dstAlphaFactor != NativePipeline::BlendFactor::OneMinusSrcAlpha) return Fail("dstA");
    if (d.colorBlendOp != NativePipeline::BlendOp::Add) return Fail("op");

    // subtract bit → ReverseSubtract + ONE/ONE path markers
    NativePipeline::Description s{};
    NativePipeline::LowerBlendState((uint16_t)(1u | (1u << 11)), false, s);
    if (!s.blendSubtract || s.colorBlendOp != NativePipeline::BlendOp::ReverseSubtract)
        return Fail("sub");

    // dest-alpha absent: GX factor 6 → One (not DstAlpha)
    NativePipeline::Description n{};
    NativePipeline::LowerBlendState((uint16_t)(1u | (6u << 5) | (6u << 8)), false, n);
    if (n.srcColorFactor != NativePipeline::BlendFactor::One) return Fail("no-da src");
    if (n.dstColorFactor != NativePipeline::BlendFactor::One) return Fail("no-da dst");

    std::printf("scr_a88_blend_state_translation_test OK\n");
    return 0;
}
