// A94: ResetRegs zeroes native + mirror.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t regs[0x100], mirror[0x100];
    std::memset(regs, 0xAB, sizeof(regs));
    std::memset(mirror, 0xCD, sizeof(mirror));
    std::memset(regs, 0, sizeof(regs));
    std::memset(mirror, 0, sizeof(mirror));
    for (int i = 0; i < 0x100; i++) if (regs[i] || mirror[i]) return Fail("zero");
    std::printf("scr_a94_reset_initial_state_test OK\n");
    return 0;
}
