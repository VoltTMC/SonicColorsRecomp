// A97: NativeBP owns BP regs + reset defaults.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
#include <cstring>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    if (NativeBP::MaskValue() != 0xFFFFFF) return Fail("mask");
    if (NativeBP::Reg(0) != 0) return Fail("zero");
    auto r = NativeBP::ApplyWord(0x0000000Fu); // GEN_MODE texgens=15
    if (!r.changed || NativeBP::Reg(0) != 0xF) return Fail("gen");
    if (g_gx.bp[0] != 0xF) return Fail("mirror");
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.numTexGens != 15 || s.numTevStages != 1) return Fail("sem");
    NativeBP::Reset();
    if (NativeBP::Reg(0) != 0 || g_gx.bp[0] != 0) return Fail("reset");
    std::printf("scr_a97_native_bp_register_ownership_test OK\n");
    return 0;
}
