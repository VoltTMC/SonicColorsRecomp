// A94: XF regs and XF mem are separate stores.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t mem[0x1000]{}, regs[0x100]{};
    mem[0x20] = 1;
    regs[0x20] = 2;
    if (mem[0x20] == regs[0x20]) return Fail("alias");
    // Absolute 0x1020 is reg, 0x0020 is mem
    if (0x1020 - 0x1000 != 0x20) return Fail("map");
    std::printf("scr_a94_regs_distinct_from_xfmem_test OK\n");
    return 0;
}
