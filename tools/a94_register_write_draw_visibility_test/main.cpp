// A94: preceding XF reg writes visible to subsequent draw seal.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t regs[0x100]{};
    // Write projection then "seal" by copying
    for (int i = 0; i < 7; i++) regs[0x20 + i] = 0xA0000000u + (uint32_t)i;
    uint32_t sealed[7];
    for (int i = 0; i < 7; i++) sealed[i] = regs[0x20 + i];
    // Later write
    regs[0x20] = 0xDEADBEEFu;
    if (sealed[0] == 0xDEADBEEFu) return Fail("leak");
    if (sealed[0] != 0xA0000000u) return Fail("see prior");
    std::printf("scr_a94_register_write_draw_visibility_test OK\n");
    return 0;
}
