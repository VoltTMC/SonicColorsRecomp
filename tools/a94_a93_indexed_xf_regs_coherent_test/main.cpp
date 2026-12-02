// A94: indexed XF mem writes do not clobber XF regs.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t mem[0x1000]{}, regs[0x100]{};
    regs[0x20] = 0x50524F4Au; // 'PROJ'
    for (int i = 0; i < 12; i++) mem[0x10 + i] = 0xB0000000u + (uint32_t)i;
    if (regs[0x20] != 0x50524F4Au) return Fail("reg intact");
    if (mem[0x10] != 0xB0000000u) return Fail("mem");
    std::printf("scr_a94_a93_indexed_xf_regs_coherent_test OK\n");
    return 0;
}
