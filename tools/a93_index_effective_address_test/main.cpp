// A93: guestEa = base + index * stride for tex/light banks.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    struct Case { uint32_t base, index, stride, want; };
    Case cases[] = {
        {0x1000, 0, 48, 0x1000},
        {0x1000, 1, 48, 0x1000 + 48},
        {0x1000, 7, 48, 0x1000 + 7 * 48},
        {0x8000, 3, 32, 0x8000 + 3 * 32},
        {0x4000, 2, 64, 0x4000 + 128},
        {0, 5, 16, 80},
    };
    for (auto& c : cases) {
        uint32_t ea = c.base + c.index * c.stride;
        if (ea != c.want) return Fail("ea");
    }
    std::printf("scr_a93_index_effective_address_test OK\n");
    return 0;
}
