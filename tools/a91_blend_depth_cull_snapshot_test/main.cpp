// A91: every supported blend/depth/cull/logic field via CaptureStateSnapshot.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    using BF = NativePipeline::BlendFactor;
    using CM = NativePipeline::CullMode;
    using CO = NativePipeline::CompareOp;

    // All GX src factors 0..7 with dest-alpha
    for (uint8_t gx = 0; gx < 8; gx++)
    {
        NativePipeline::StateSnapshot s{};
        NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (gx << 8)), 0, 0, 1, s);
        NativePipeline::Description d{};
        NativePipeline::LowerBlendState((uint16_t)(1u | (gx << 8)), true, d);
        if (s.srcColorFactor != d.srcColorFactor) return Fail("src table");
    }
    // Dst factors
    for (uint8_t gx = 0; gx < 8; gx++)
    {
        NativePipeline::StateSnapshot s{};
        NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (gx << 5)), 0, 0, 1, s);
        NativePipeline::Description d{};
        NativePipeline::LowerBlendState((uint16_t)(1u | (gx << 5)), true, d);
        if (s.dstColorFactor != d.dstColorFactor) return Fail("dst table");
    }

    // Subtract + logic op
    {
        const uint16_t c = (uint16_t)(1u | (1u << 1) | (1u << 11) | (6u << 12)); // xor
        NativePipeline::StateSnapshot s{};
        NativePipeline::CaptureStateSnapshot(c, 0, 0, 1, s);
        if (!s.blendSubtract || s.colorBlendOp != NativePipeline::BlendOp::ReverseSubtract)
            return Fail("sub");
        if (!s.logicOpEnable || s.logicOp != NativePipeline::LogicOp::Xor) return Fail("logic");
    }

    // Depth compares 0..7
    for (uint8_t c = 0; c < 8; c++)
    {
        NativePipeline::StateSnapshot s{};
        NativePipeline::CaptureStateSnapshot(0, (uint8_t)(1u | (c << 1)), 0, 0, s);
        if (s.depthCompare != static_cast<CO>(c)) return Fail("depth cmp");
    }

    // Cull modes
    NativePipeline::StateSnapshot n{}, b{}, f{}, a{};
    NativePipeline::CaptureStateSnapshot(0, 0, 0, 0, n);
    NativePipeline::CaptureStateSnapshot(0, 0, 1, 0, b);
    NativePipeline::CaptureStateSnapshot(0, 0, 2, 0, f);
    NativePipeline::CaptureStateSnapshot(0, 0, 3, 0, a); // cull-all → None at seal
    if (n.cull != CM::None || b.cull != CM::Back || f.cull != CM::Front || a.cull != CM::None)
        return Fail("cull");

    // Colour write mask RGB-only (no dest alpha)
    NativePipeline::StateSnapshot m{};
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u << 3), 0, 0, 0, m);
    if (m.colorWriteMask != 0x7) return Fail("mask rgb");
    if (m.srcColorFactor == BF::DstAlpha) return Fail("no da"); // sanity

    std::printf("scr_a91_blend_depth_cull_snapshot_test OK\n");
    return 0;
}
