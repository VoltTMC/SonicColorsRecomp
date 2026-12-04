// A97: multi-register fog depends on F1+E8 coherently.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0xF1000000u | (5u << 21) | (1u << 20)); // fsel=5 proj
    NativeShader::MaterialSnapshot a{};
    NativeBP::FillMaterialBpFields(a);
    NativeBP::ApplyWord(0xE8000400u);
    NativeShader::MaterialSnapshot b{};
    NativeBP::FillMaterialBpFields(b);
    if ((a.fogType & 7) != 5 || ((a.fogType >> 3) & 1) != 1) return Fail("a");
    if (((b.fogType >> 4) & 1) != 1) return Fail("b range");
    std::printf("scr_a97_multi_register_semantic_consistency_test OK\n");
    return 0;
}
