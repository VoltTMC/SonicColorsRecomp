// A97: GEN_MODE drives texgens/chans/stages/cull.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    uint32_t gen = 3u | (2u << 4) | (3u << 10) | (1u << 14); // tex=3,chans=2,stages=4,cull back
    NativeBP::ApplyWord(gen);
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.numTexGens != 3 || s.numColorChans != 2 || s.numTevStages != 4) return Fail("mat");
    if (NativeBP::GxCullBits() != 1) return Fail("cull");
    if (NativeBP::PipelineSnap().cull != NativePipeline::CullMode::Back) return Fail("pipe cull");
    std::printf("scr_a97_gen_mode_fields_test OK\n");
    return 0;
}
