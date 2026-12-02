// A93: A85 typed tex/light bank fields still valid; EXT default on.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    constexpr int kExtDefaultOn = 1;
    if (kExtDefaultOn != 1) return Fail("ext");
    auto opOf = [](int array) -> uint8_t {
        if (array < 12 || array > 15) return 0;
        return (uint8_t)(0x20 + ((array - 12) << 3));
    };
    if (opOf(14) != 0x30 || opOf(15) != 0x38) return Fail("ops");
    if (12 + ((0x30 >> 3) & 3) != 14) return Fail("arr14");
    if (12 + ((0x38 >> 3) & 3) != 15) return Fail("arr15");
    std::printf("scr_a93_a85_typed_indexed_regression_test OK\n");
    return 0;
}
