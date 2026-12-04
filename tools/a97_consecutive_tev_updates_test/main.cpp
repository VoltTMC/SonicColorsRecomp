// A97: consecutive TEV comb writes update semantic stages in order.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x00000400u); // 1 stage → ((0>>10)&15)+1 wait need 2 stages: bits 10..13 = 1
    NativeBP::ApplyWord(0x00000400u | (1u << 10)); // numTevStages=2
    NativeBP::ApplyWord(0xC0000011u);
    NativeBP::ApplyWord(0xC1000022u);
    NativeBP::ApplyWord(0xC2000033u);
    NativeBP::ApplyWord(0xC3000044u);
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.numTevStages != 2) return Fail("stages");
    if (s.colorComb[0] != 0x11 || s.alphaComb[0] != 0x22) return Fail("s0");
    if (s.colorComb[1] != 0x33 || s.alphaComb[1] != 0x44) return Fail("s1");
    std::printf("scr_a97_consecutive_tev_updates_test OK\n");
    return 0;
}
