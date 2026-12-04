// A97: BP ApplyWord and XF WriteRegWords are independent ordered ops (no cross-clobber).
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include "../../runtime/render/native_transform.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeTransform::ResetRegs();
    NativeBP::ApplyWord(0x41001234u);
    uint32_t w = 0x3F800000u;
    NativeTransform::WriteRegWords(0x1020, 1, &w);
    if (NativeBP::Reg(0x41) != 0x1234) return Fail("bp");
    if (NativeTransform::Reg(0x20) != w) return Fail("xf");
    NativeBP::ApplyWord(0x41005678u);
    if (NativeTransform::Reg(0x20) != w) return Fail("xf keep");
    std::printf("scr_a97_bp_xf_ordering_test OK\n");
    return 0;
}
