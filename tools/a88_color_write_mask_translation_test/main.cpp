// A88: CMODE0 colour/alpha update bits → RGBA write mask.
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // colour update only
    if (NativePipeline::LowerColorWriteMask((uint16_t)(1u << 3), true) != 0x7) return Fail("rgb");
    // colour + alpha with dest alpha
    if (NativePipeline::LowerColorWriteMask((uint16_t)((1u << 3) | (1u << 4)), true) != 0xF)
        return Fail("rgba");
    // alpha update ignored without dest alpha
    if (NativePipeline::LowerColorWriteMask((uint16_t)((1u << 3) | (1u << 4)), false) != 0x7)
        return Fail("no-a");
    // neither → 0
    if (NativePipeline::LowerColorWriteMask(0, true) != 0) return Fail("none");

    std::printf("scr_a88_color_write_mask_translation_test OK\n");
    return 0;
}
