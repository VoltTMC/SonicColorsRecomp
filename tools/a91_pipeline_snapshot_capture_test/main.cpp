// A91: CaptureStateSnapshot lowers CMODE0/ZMode/GEN_MODE into typed StateSnapshot.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // enable | color/alpha update | dst=INV_SRC_ALPHA(5) | src=SRC_ALPHA(4)
    const uint16_t cmode = (uint16_t)(1u | (1u << 3) | (1u << 4) | (5u << 5) | (4u << 8));
    const uint8_t zm = (uint8_t)(1u | (3u << 1) | 0x10u); // test+leq+write
    NativePipeline::StateSnapshot s{};
    NativePipeline::CaptureStateSnapshot(cmode, zm, 1 /* cull back */, 1, s);
    if (!s.sealed) return Fail("sealed");
    if (s.cull != NativePipeline::CullMode::Back) return Fail("cull");
    if (!s.depthTest || !s.depthWrite) return Fail("depth en");
    if (s.depthCompare != NativePipeline::CompareOp::LessOrEqual) return Fail("cmp");
    if (!s.blendEnable) return Fail("blend");
    if (s.srcColorFactor != NativePipeline::BlendFactor::SrcAlpha) return Fail("src");
    if (s.dstColorFactor != NativePipeline::BlendFactor::OneMinusSrcAlpha) return Fail("dst");
    if (s.colorWriteMask != 0xF) return Fail("mask"); // RGB+A with dest-alpha
    if (!s.hasDestAlpha) return Fail("da");
    if (s.frontFaceClockwise != 1) return Fail("ff");

    // Cull front + no colour update
    NativePipeline::StateSnapshot t{};
    NativePipeline::CaptureStateSnapshot(0, 0, 2, 0, t);
    if (t.cull != NativePipeline::CullMode::Front) return Fail("front");
    if (t.blendEnable || t.depthTest || t.colorWriteMask != 0) return Fail("off");

    std::printf("scr_a91_pipeline_snapshot_capture_test OK\n");
    return 0;
}
