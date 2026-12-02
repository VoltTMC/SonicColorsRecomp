// A88: equivalent GX encodings that lower to the same host factors share identity.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Two CMODE0 words with same enable/src/dst/subtract → same lowered factors.
    NativePipeline::Description a{}, b{};
    const uint16_t w = (uint16_t)(1u | (5u << 5) | (4u << 8));
    NativePipeline::LowerBlendState(w, true, a);
    NativePipeline::LowerBlendState(w, true, b);
    a.schemaVersion = b.schemaVersion = 3;
    a.depthCompare = b.depthCompare = NativePipeline::CompareOp::LessOrEqual;
    if (a != b || NativePipeline::Hash(a) != NativePipeline::Hash(b)) return Fail("canon");

    // Dest-alpha true vs false changes factor 6 lowering → distinct.
    NativePipeline::Description c{}, d{};
    const uint16_t w6 = (uint16_t)(1u | (6u << 5) | (6u << 8));
    NativePipeline::LowerBlendState(w6, true, c);
    NativePipeline::LowerBlendState(w6, false, d);
    if (c.srcColorFactor == d.srcColorFactor) return Fail("da diverge");
    if (NativePipeline::Hash(c) == NativePipeline::Hash(d)) return Fail("da hash");

    const NativePipeline::Description* p1 = NativePipeline::Intern(a);
    const NativePipeline::Description* p2 = NativePipeline::Intern(b);
    if (p1 != p2) return Fail("intern");

    std::printf("scr_a88_pipeline_state_canonicalisation_test OK\n");
    return 0;
}
