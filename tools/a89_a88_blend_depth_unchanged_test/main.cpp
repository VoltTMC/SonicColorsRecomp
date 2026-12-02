// A89: schema 3 preserves A88 blend/depth/logic lowering semantics.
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
    const uint16_t cmode = (uint16_t)(1u | (5u << 5) | (4u << 8) | (1u << 3) | (1u << 4));
    NativePipeline::LowerBlendState(cmode, true, d);
    d.colorWriteMask = NativePipeline::LowerColorWriteMask(cmode, true);
    d.depthCompare = NativePipeline::FromGxDepthCompare(3);
    d.depthTest = 1;
    d.depthWrite = 1;
    d.cull = NativePipeline::FromGxCullBits(1);
    d.schemaVersion = 3;

    if (!d.blendEnable) return Fail("en");
    if (d.srcColorFactor != NativePipeline::BlendFactor::SrcAlpha) return Fail("src");
    if (d.dstColorFactor != NativePipeline::BlendFactor::OneMinusSrcAlpha) return Fail("dst");
    if (d.colorWriteMask != 0xF) return Fail("cwm");
    if (d.depthCompare != NativePipeline::CompareOp::LessOrEqual) return Fail("z");
    if (d.logicOpEnable) return Fail("logic off");
    if (d.cull != NativePipeline::CullMode::Back) return Fail("cull");
    if (d.schemaVersion != 3) return Fail("schema");

    std::printf("scr_a89_a88_blend_depth_unchanged_test OK\n");
    return 0;
}
