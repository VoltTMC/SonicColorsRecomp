// A97: blend/depth/logic-op from NativeBP pipeline snap.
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
    NativeBP::ApplyWord(0x43000001u);
    const auto& p = NativeBP::PipelineSnap();
    if (!p.sealed || !p.blendEnable || !p.depthTest || !p.depthWrite) return Fail("pipe");
    if (p.srcColorFactor != NativePipeline::BlendFactor::SrcAlpha) return Fail("src");
    std::printf("scr_a97_blend_depth_logicop_state_test OK\n");
    return 0;
}
