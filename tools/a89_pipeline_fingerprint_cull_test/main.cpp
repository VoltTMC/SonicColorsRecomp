// A89: cull / frontFace fields flip Description identity.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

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
    base.cull = NativePipeline::CullMode::Back;
    base.frontFaceClockwise = 1;
    base.depthTest = 1;
    base.blendEnable = 0;
    base.colorWriteMask = 0xF;
    const uint64_t h0 = NativePipeline::Hash(base);

    NativePipeline::Description front = base;
    front.cull = NativePipeline::CullMode::Front;
    Expect(front != base, "front neq");
    Expect(NativePipeline::Hash(front) != h0, "front hash");

    NativePipeline::Description none = base;
    none.cull = NativePipeline::CullMode::None;
    Expect(none != base, "none neq");
    Expect(NativePipeline::Hash(none) != h0, "none hash");

    NativePipeline::Description ccw = base;
    ccw.frontFaceClockwise = 0;
    Expect(ccw != base, "ff neq");
    Expect(NativePipeline::Hash(ccw) != h0, "ff hash");

    // A88 blend still distinguishes under schema 3
    NativePipeline::Description blend = base;
    blend.blendEnable = 1;
    blend.srcColorFactor = NativePipeline::BlendFactor::SrcAlpha;
    Expect(blend != base, "blend");
    Expect(NativePipeline::Hash(blend) != h0, "blend hash");

    std::printf("scr_a89_pipeline_fingerprint_cull_test OK\n");
    return g ? 1 : 0;
}
