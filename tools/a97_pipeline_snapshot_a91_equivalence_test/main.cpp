// A97: NativeBP PipelineSnap ≡ A91 CaptureStateSnapshot from same words.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    uint16_t cmode = (uint16_t)(1u | (1u << 3) | (1u << 4) | (5u << 5) | (4u << 8));
    NativeBP::ApplyWord(0x41000000u | cmode);
    NativeBP::ApplyWord(0x40000000u | 1u | (3u << 1) | 0x10u);
    NativeBP::ApplyWord(0x00004000u); // cull back
    NativeBP::ApplyWord(0x43000001u);
    NativePipeline::StateSnapshot oracle{};
    NativePipeline::CaptureStateSnapshot(cmode, (uint8_t)(NativeBP::ZMode() & 0x1F),
                                         NativeBP::GxCullBits(), (uint8_t)NativeBP::PixelFormat(), oracle);
    const auto& native = NativeBP::PipelineSnap();
    if (native != oracle) return Fail("neq");
    std::printf("scr_a97_pipeline_snapshot_a91_equivalence_test OK\n");
    return 0;
}
