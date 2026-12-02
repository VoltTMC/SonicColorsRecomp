// A88: GX Z-mode compare bits → host CompareOp.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    using CO = NativePipeline::CompareOp;
    if (NativePipeline::FromGxDepthCompare(0) != CO::Never) return Fail("never");
    if (NativePipeline::FromGxDepthCompare(1) != CO::Less) return Fail("less");
    if (NativePipeline::FromGxDepthCompare(3) != CO::LessOrEqual) return Fail("le");
    if (NativePipeline::FromGxDepthCompare(7) != CO::Always) return Fail("always");
    if (NativePipeline::FromGxDepthCompare(0xF3) != CO::LessOrEqual) return Fail("mask");

    // Depth enable/write are bools on Description (from batch), not GX words.
    NativePipeline::Description d{};
    d.depthTest = 1;
    d.depthWrite = 0;
    d.depthCompare = CO::Always;
    if (!d.depthTest || d.depthWrite || d.depthCompare != CO::Always) return Fail("fields");

    std::printf("scr_a88_depth_state_translation_test OK\n");
    return 0;
}
