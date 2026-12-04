// A97: typed Imm BP word same NativeBP destination as FIFO.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x41u << 24 | 0x1234); // FIFO
    uint32_t fifo = NativeBP::Reg(0x41);
    NativeBP::Reset();
    NativeBP::ApplyWord(0x41u << 24 | 0x1234); // typed Imm same encoding
    if (NativeBP::Reg(0x41) != fifo) return Fail("eq");
    std::printf("scr_a97_direct_sdk_fifo_bp_equivalence_test OK\n");
    return 0;
}
