// A97: alpha compare + indirect stage/order semantics.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    // GEN_MODE: 1 ind stage
    NativeBP::ApplyWord(0x00000000u | (1u << 16));
    NativeBP::ApplyWord(0x27001234u);
    NativeBP::ApplyWord(0x10000055u); // tevInd0
    // alpha: comp0=4,comp1=6,logic=1 in bits 16..
    uint32_t af = (4u << 16) | (6u << 19) | (1u << 22);
    NativeBP::ApplyWord(0xF3000000u | af);
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.numIndStages != 1 || s.indOrder != 0x1234) return Fail("ind");
    if (s.tevInd[0] != 0x55) return Fail("tevind");
    if (s.alphaFunc != (4 | (6 << 3) | (1 << 6))) return Fail("alpha");
    std::printf("scr_a97_alpha_compare_indirect_state_test OK\n");
    return 0;
}
