// A89: sticky/cache identity uses native CullMode equality.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    NativePipeline::Description a{};
    a.schemaVersion = 3;
    a.cull = NativePipeline::CullMode::Back;
    a.frontFaceClockwise = 1;
    a.depthCompare = NativePipeline::CompareOp::LessOrEqual;
    a.colorWriteMask = 0xF;
    a.srcColorFactor = NativePipeline::BlendFactor::SrcAlpha;
    a.dstColorFactor = NativePipeline::BlendFactor::OneMinusSrcAlpha;

    NativePipeline::Description b = a;
    if (!(a == b)) return Fail("eq");
    if (NativePipeline::Hash(a) != NativePipeline::Hash(b)) return Fail("hash");
    if (NativePipeline::Intern(a) != NativePipeline::Intern(b)) return Fail("reuse");

    b.cull = NativePipeline::CullMode::Front;
    if (a == b) return Fail("neq");
    if (NativePipeline::Intern(a) == NativePipeline::Intern(b)) return Fail("miss");

    std::printf("scr_a89_sticky_pipeline_cull_reuse_test OK\n");
    return 0;
}
