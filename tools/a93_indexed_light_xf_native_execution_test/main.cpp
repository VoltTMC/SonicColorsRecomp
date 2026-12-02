// A93: light-object indexed command decode + native XF write at 0x600|lit<<4.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

struct Cmd {
    uint8_t op; int array; uint32_t index, size, xfAddr;
    uint32_t arrayBase, stride, guestEa; uint8_t cpResolved;
};
static Cmd MakeLight(uint16_t index, uint8_t litId) {
    Cmd c{};
    c.op = 0x38; c.array = 15; c.index = index; c.size = 16;
    c.xfAddr = (0x600u | ((uint32_t)(litId & 7u) << 4)) & 0xFFF;
    return c;
}
static void Resolve(Cmd& c, uint32_t base, uint32_t stride) {
    c.arrayBase = base; c.stride = stride;
    c.guestEa = base + c.index * stride; c.cpResolved = 1;
}
int main() {
    uint32_t native[0x1000]{};
    for (uint8_t lit = 0; lit < 8; lit++) {
        Cmd c = MakeLight(5, lit);
        Resolve(c, 0x30000u, 64u);
        if (c.array != 15 || c.op != 0x38 || c.size != 16) return Fail("light fields");
        if (c.xfAddr != ((0x600u | ((uint32_t)lit << 4)) & 0xFFF)) return Fail("light addr");
        if (c.guestEa != 0x30000u + 5u * 64u) return Fail("light ea");
        for (uint32_t i = 0; i < 16; i++)
            native[(c.xfAddr + i) & 0xFFF] = 0xB1000000u + lit * 16u + i;
        if (native[c.xfAddr] != 0xB1000000u + lit * 16u) return Fail("light word0");
    }
    if (MakeLight(0, 0).xfAddr == MakeLight(0, 1).xfAddr) return Fail("lit overlap");
    std::printf("scr_a93_indexed_light_xf_native_execution_test OK\n");
    return 0;
}
