// A89: CW fronts + cull face names match pre-A89 GfxCullHwMode guest behaviour.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/render/native_pipeline.h"
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Default: no cull; Colors always seal CW fronts.
    NativePipeline::Description d{};
    d.schemaVersion = 3;
    d.cull = NativePipeline::FromGxCullBits(0);
    d.frontFaceClockwise = 1;
    if (d.cull != NativePipeline::CullMode::None) return Fail("def cull");
    if (!d.frontFaceClockwise) return Fail("cw");

    // GX cull-back → host Back (discard CW? no — discard back faces with CW front)
    if (NativePipeline::FromGxCullBits(1) != NativePipeline::CullMode::Back) return Fail("back");
    // Matches legacy hw mode numbering used by Vulkan/D3D (2 = cull back).
    if (static_cast<uint8_t>(NativePipeline::CullMode::Back) != GfxCullHwMode(GfxCull::Back))
        return Fail("hw back");
    if (static_cast<uint8_t>(NativePipeline::CullMode::Front) != GfxCullHwMode(GfxCull::Front))
        return Fail("hw front");
    if (static_cast<uint8_t>(NativePipeline::CullMode::None) != GfxCullHwMode(GfxCull::None))
        return Fail("hw none");

    // GfxCullFromGx then FromGfxCull preserves winding contract (A4j).
    if (NativePipeline::FromGfxCull(static_cast<uint8_t>(GfxCullFromGx(1))) !=
        NativePipeline::CullMode::Back)
        return Fail("fromgx1");
    if (NativePipeline::FromGfxCull(static_cast<uint8_t>(GfxCullFromGx(2))) !=
        NativePipeline::CullMode::Front)
        return Fail("fromgx2");

    std::printf("scr_a89_cull_winding_semantics_test OK\n");
    return 0;
}
