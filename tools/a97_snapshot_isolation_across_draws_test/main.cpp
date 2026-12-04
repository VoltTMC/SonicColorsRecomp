// A97: later BP writes do not mutate a previously copied snapshot.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0xC00000AAu);
    NativeShader::MaterialSnapshot sealed{};
    NativeBP::FillMaterialBpFields(sealed);
    sealed.sealed = 1;
    const uint32_t kept = sealed.colorComb[0];
    NativeBP::ApplyWord(0xC00000BBu);
    if (sealed.colorComb[0] != kept || kept != 0xAA) return Fail("mat leak");
    NativePipeline::StateSnapshot pipe = NativeBP::PipelineSnap(); // value copy
    const auto depth = pipe.depthTest;
    NativeBP::ApplyWord(0x40000000u); // clear zmode
    if (pipe.depthTest != depth) return Fail("pipe leak");
    std::printf("scr_a97_snapshot_isolation_across_draws_test OK\n");
    return 0;
}
