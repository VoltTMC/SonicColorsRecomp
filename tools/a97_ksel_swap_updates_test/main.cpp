// A97: KSEL register updates semantic ksel[].
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0xF60000AAu);
    NativeBP::ApplyWord(0xF70000BBu);
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.ksel[0] != 0xAA || s.ksel[1] != 0xBB) return Fail("ksel");
    std::printf("scr_a97_ksel_swap_updates_test OK\n");
    return 0;
}
