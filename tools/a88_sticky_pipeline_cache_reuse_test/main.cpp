// A88: sticky/cache identity uses Description equality on native blend/depth fields.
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
    NativePipeline::Description a{};
    a.schemaVersion = 2;
    a.blendEnable = 1;
    a.srcColorFactor = NativePipeline::BlendFactor::SrcAlpha;
    a.dstColorFactor = NativePipeline::BlendFactor::OneMinusSrcAlpha;
    a.srcAlphaFactor = NativePipeline::BlendFactor::SrcAlpha;
    a.dstAlphaFactor = NativePipeline::BlendFactor::OneMinusSrcAlpha;
    a.depthCompare = NativePipeline::CompareOp::LessOrEqual;
    a.colorWriteMask = 0xF;

    NativePipeline::Description b = a;
    // Sticky hit: identical native Description.
    if (!(a == b)) return Fail("eq");
    if (NativePipeline::Hash(a) != NativePipeline::Hash(b)) return Fail("hash");

    // Sticky miss: one native factor differs (not raw GX word).
    b.srcColorFactor = NativePipeline::BlendFactor::One;
    if (a == b) return Fail("neq");
    if (NativePipeline::Hash(a) == NativePipeline::Hash(b)) return Fail("hash miss");

    const NativePipeline::Description* p1 = NativePipeline::Intern(a);
    const NativePipeline::Description* p2 = NativePipeline::Intern(a);
    const NativePipeline::Description* p3 = NativePipeline::Intern(b);
    if (p1 != p2) return Fail("reuse");
    if (p3 == p1) return Fail("distinct");

    std::printf("scr_a88_sticky_pipeline_cache_reuse_test OK\n");
    return 0;
}
