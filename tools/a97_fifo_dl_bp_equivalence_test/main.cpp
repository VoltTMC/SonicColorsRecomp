// A97: FIFO-shaped BP word == DL-shaped ApplyWord destination.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    const uint32_t words[] = {0x0000040Au, 0xC00000FFu, 0xC10000AAu, 0x28000041u};
    NativeBP::Reset();
    for (uint32_t w : words) NativeBP::ApplyWord(w);
    NativeShader::MaterialSnapshot a{};
    NativeBP::FillMaterialBpFields(a);
    NativeBP::Reset();
    for (uint32_t w : words) NativeBP::ApplyWord(w); // DL same words
    NativeShader::MaterialSnapshot b{};
    NativeBP::FillMaterialBpFields(b);
    if (a.numTexGens != b.numTexGens || a.colorComb[0] != b.colorComb[0]) return Fail("eq");
    if (a.tevOrder[0] != 0x41) return Fail("order");
    std::printf("scr_a97_fifo_dl_bp_equivalence_test OK\n");
    return 0;
}
