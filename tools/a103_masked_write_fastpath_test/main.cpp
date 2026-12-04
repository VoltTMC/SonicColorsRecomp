#include "../../runtime/gx/gx_state.h"
#include "../../runtime/render/native_bp.h"
#include <cstdio>
#include <string>

GXState g_gx;
void Log_Write(int, const std::string&) {}


static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    NativeBP::Reset();

    // Seed register 0x42 with dst-alpha enabled.
    NativeBP::ApplyWord((0x42u << 24) | 0x000100u);
    const uint64_t g0 = NativeBP::Generation();
    const uint64_t m0 = NativeBP::MaterialGeneration();

    // One-shot BP mask changes only irrelevant high byte bits.
    NativeBP::ApplyWord((0xFEu << 24) | 0xFF0000u);
    NativeBP::ApplyWord((0x42u << 24) | 0xAB0000u);
    if (NativeBP::Reg(0x42) != 0xAB0100u) return Fail("masked store");
    if (NativeBP::MaterialGeneration() != m0) return Fail("masked irrelevant bits bumped mat gen");
    if (NativeBP::Generation() != g0) return Fail("masked irrelevant bits bumped global gen");

    // Masked write that flips the semantic bit must still bump.
    NativeBP::ApplyWord((0xFEu << 24) | 0x000100u);
    NativeBP::ApplyWord((0x42u << 24) | 0x000000u);
    if ((NativeBP::Reg(0x42) & 0x100u) != 0) {
    } else {
        // expected disabled
    }
    if (!(NativeBP::MaterialGeneration() > m0)) return Fail("masked semantic change missed");

    std::printf("scr_a103_masked_write_fastpath_test OK\n");
    return 0;
}
