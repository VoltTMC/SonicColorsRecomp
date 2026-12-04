// A97: BP mask (0xFE) + partial write semantics.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x4100ABCDu);
    if (NativeBP::Reg(0x41) != 0xABCD) return Fail("full");
    NativeBP::ApplyWord(0xFE0000FFu); // mask low byte
    NativeBP::ApplyWord(0x41001234u); // only low byte applies
    if (NativeBP::Reg(0x41) != 0xAB34) return Fail("partial");
    if (g_gx.bp[0x41] != 0xAB34) return Fail("mirror");
    if (NativeBP::MaskValue() != 0xFFFFFF) return Fail("mask reset");
    std::printf("scr_a97_bp_mask_partial_write_test OK\n");
    return 0;
}
