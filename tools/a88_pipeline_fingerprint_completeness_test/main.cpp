// A88: each blend/depth semantic field flips Description identity/hash.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>
#include <cstring>

static int g = 0;
static void Expect(bool ok, const char* m)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", m);
        ++g;
    }
}

int main()
{
    NativePipeline::Description base{};
    base.schemaVersion = 3;
    base.depthTest = 1;
    base.depthWrite = 1;
    base.depthCompare = NativePipeline::CompareOp::LessOrEqual;
    base.blendEnable = 1;
    base.srcColorFactor = NativePipeline::BlendFactor::SrcAlpha;
    base.dstColorFactor = NativePipeline::BlendFactor::OneMinusSrcAlpha;
    base.srcAlphaFactor = NativePipeline::BlendFactor::SrcAlpha;
    base.dstAlphaFactor = NativePipeline::BlendFactor::OneMinusSrcAlpha;
    base.colorWriteMask = 0xF;
    const uint64_t h0 = NativePipeline::Hash(base);

    auto mut = [&](const char* name, auto&& fn) {
        NativePipeline::Description d = base;
        fn(d);
        Expect(d != base, name);
        Expect(NativePipeline::Hash(d) != h0, name);
    };

    mut("blendEn", [](NativePipeline::Description& d) { d.blendEnable = 0; });
    mut("srcC", [](NativePipeline::Description& d) { d.srcColorFactor = NativePipeline::BlendFactor::One; });
    mut("dstC", [](NativePipeline::Description& d) { d.dstColorFactor = NativePipeline::BlendFactor::Zero; });
    mut("srcA", [](NativePipeline::Description& d) { d.srcAlphaFactor = NativePipeline::BlendFactor::One; });
    mut("dstA", [](NativePipeline::Description& d) { d.dstAlphaFactor = NativePipeline::BlendFactor::Zero; });
    mut("sub", [](NativePipeline::Description& d) {
        d.blendSubtract = 1;
        d.colorBlendOp = NativePipeline::BlendOp::ReverseSubtract;
    });
    mut("cwm", [](NativePipeline::Description& d) { d.colorWriteMask = 0x7; });
    mut("ztest", [](NativePipeline::Description& d) { d.depthTest = 0; });
    mut("zwrite", [](NativePipeline::Description& d) { d.depthWrite = 0; });
    mut("zcmp", [](NativePipeline::Description& d) { d.depthCompare = NativePipeline::CompareOp::Always; });
    mut("logic", [](NativePipeline::Description& d) {
        d.logicOpEnable = 1;
        d.logicOp = NativePipeline::LogicOp::Xor;
    });
    mut("hasDA", [](NativePipeline::Description& d) { d.hasDestAlpha = 1; });

    std::printf("scr_a88_pipeline_fingerprint_completeness_test OK\n");
    return g ? 1 : 0;
}
