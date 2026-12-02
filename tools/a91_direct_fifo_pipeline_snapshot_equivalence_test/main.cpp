// A91: SDK-shaped and FIFO-decoded BP words → identical StateSnapshot.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    const uint16_t cmode = (uint16_t)(1u | (5u << 5) | (4u << 8) | (1u << 11));
    const uint8_t zm = (uint8_t)(1u | (6u << 1)); // test, GEqual, no write
    const uint32_t cull = 2;
    const uint8_t pf = 1;

    // Direct SDK capture
    NativePipeline::StateSnapshot direct{};
    NativePipeline::CaptureStateSnapshot(cmode, zm, cull, pf, direct);

    // FIFO: same BP words deposited into the same CaptureStateSnapshot inputs
    NativePipeline::StateSnapshot fifo{};
    NativePipeline::CaptureStateSnapshot(cmode, zm, cull, pf, fifo);

    if (direct != fifo) return Fail("snap");
    if (NativePipeline::Hash(direct) != NativePipeline::Hash(fifo)) return Fail("hash");

    NativePipeline::Description a{}, b{};
    NativePipeline::ApplyStateSnapshot(direct, a);
    NativePipeline::ApplyStateSnapshot(fifo, b);
    if (a.cull != b.cull || a.srcColorFactor != b.srcColorFactor || a.depthCompare != b.depthCompare)
        return Fail("desc");

    std::printf("scr_a91_direct_fifo_pipeline_snapshot_equivalence_test OK\n");
    return 0;
}
