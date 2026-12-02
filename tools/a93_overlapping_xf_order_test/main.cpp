// A93: consecutive indexed cmds writing overlapping XF ranges keep order.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    uint32_t xf[0x1000]{};
    // First write 12 words at 0x10, then overlapping 8 words at 0x14.
    for (uint32_t i = 0; i < 12; i++) xf[0x10 + i] = 0xA0000000u + i;
    for (uint32_t i = 0; i < 8; i++) xf[0x14 + i] = 0xB0000000u + i;
    if (xf[0x10] != 0xA0000000u) return Fail("keep head");
    if (xf[0x13] != 0xA0000003u) return Fail("keep mid");
    if (xf[0x14] != 0xB0000000u) return Fail("overlap first");
    if (xf[0x1B] != 0xB0000007u) return Fail("overlap last");
    if (xf[0x1B] == 0xA000000Bu) return Fail("stale");
    std::printf("scr_a93_overlapping_xf_order_test OK\n");
    return 0;
}
