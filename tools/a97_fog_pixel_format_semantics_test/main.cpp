// A97: fog + pixel-format semantic updates.
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
GXState g_gx;
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    NativeBP::Reset();
    NativeBP::ApplyWord(0x43000001u); // RGBA6
    NativeBP::ApplyWord(0xF1000000u | (4u << 21)); // fsel=4
    NativeBP::ApplyWord(0xE8000400u); // range bit
    NativeShader::MaterialSnapshot s{};
    NativeBP::FillMaterialBpFields(s);
    if (s.pixelFormat != 1) return Fail("pf");
    if ((s.fogType & 7) != 4) return Fail("fog");
    if (((s.fogType >> 4) & 1) != 1) return Fail("range");
    std::printf("scr_a97_fog_pixel_format_semantics_test OK\n");
    return 0;
}
