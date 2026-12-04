// A98: A97 NativeBP ownership + mask still work via ApplyWord.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0xFE0000FFu);
    NativeBP::ApplyWord(0x4100ABCDu);
    if ((NativeBP::Reg(0x41) & 0xFF) != 0xCD) return Fail("mask");
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.numTevStages < 1) return Fail("sem");
    std::printf("scr_a98_a97_bp_ownership_regression_test OK\n");
    return 0;
}
