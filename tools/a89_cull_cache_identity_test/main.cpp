// A89: identical native cull state → same Intern identity.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    NativePipeline::ResetStats();
    NativePipeline::Description a{};
    a.schemaVersion = 3;
    a.cull = NativePipeline::FromGxCullBits(1); // Back
    a.frontFaceClockwise = 1;
    a.depthCompare = NativePipeline::CompareOp::LessOrEqual;
    a.colorWriteMask = 0xF;

    NativePipeline::Description b = a;
    b.cull = NativePipeline::FromGfxCull(2); // Back via GfxCull
    if (a != b) return Fail("canon");
    if (NativePipeline::Hash(a) != NativePipeline::Hash(b)) return Fail("hash");

    const NativePipeline::Description* p1 = NativePipeline::Intern(a);
    const NativePipeline::Description* p2 = NativePipeline::Intern(b);
    if (p1 != p2) return Fail("intern");

    NativePipeline::Description c = a;
    c.cull = NativePipeline::CullMode::Front;
    if (NativePipeline::Intern(c) == p1) return Fail("distinct");

    std::printf("scr_a89_cull_cache_identity_test OK\n");
    return 0;
}
