// A94: valid/invalid XF register absolute ranges.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    auto ok = [](uint32_t a, uint32_t n) {
        return a >= 0x1000 && a < 0x1100 && (a - 0x1000) + n <= 0x100;
    };
    if (!ok(0x1000, 1) || !ok(0x10FF, 1) || !ok(0x1000, 0x100)) return Fail("valid");
    if (ok(0x0FFF, 1) || ok(0x1100, 1) || ok(0x1080, 0x90)) return Fail("invalid");
    // Special indices used by game
    const uint32_t used[] = {0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10,0x11,0x12,0x18,0x19,0x1A,0x20,0x3F,0x40,0x50};
    for (uint32_t u : used) if (!ok(0x1000u + u, 1)) return Fail("named");
    std::printf("scr_a94_xf_register_range_validation_test OK\n");
    return 0;
}
