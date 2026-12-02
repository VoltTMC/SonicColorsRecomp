// A88: CMODE0 logic-enable / logic-op bits seal into Description.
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
    // logic enable (bit1) + XOR (6) in bits12..15; blend off
    const uint16_t cmode = (uint16_t)((1u << 1) | (6u << 12));
    NativePipeline::LowerBlendState(cmode, false, d);
    if (d.blendEnable) return Fail("blend off");
    if (!d.logicOpEnable) return Fail("logic en");
    if (d.logicOp != NativePipeline::LogicOp::Xor) return Fail("xor");

    NativePipeline::Description e{};
    NativePipeline::LowerBlendState(1u, false, e); // blend only
    if (e.logicOpEnable) return Fail("logic off");

    // Enable/disable changes identity
    NativePipeline::Description a = d, b = d;
    b.logicOpEnable = 0;
    if (a == b) return Fail("identity");

    std::printf("scr_a88_logic_op_translation_test OK\n");
    return 0;
}
