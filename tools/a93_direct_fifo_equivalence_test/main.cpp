// A93: MakeTex/Light ≡ FIFO unpack; same resolved EA + XF words.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

struct Cmd {
    uint8_t op; int array; uint32_t index, size, xfAddr;
};
static Cmd MakeTex(uint16_t index, uint32_t texIdx, uint8_t type) {
    Cmd c{}; c.op = 0x30; c.array = 14; c.index = index;
    c.size = (type == 1u) ? 8u : 12u;
    c.xfAddr = (texIdx < 0x40u) ? ((texIdx << 2) & 0xFFF)
                                : ((0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF);
    return c;
}
static Cmd MakeLight(uint16_t index, uint8_t lit) {
    Cmd c{}; c.op = 0x38; c.array = 15; c.index = index; c.size = 16;
    c.xfAddr = (0x600u | ((uint32_t)(lit & 7u) << 4)) & 0xFFF;
    return c;
}
static Cmd Unpack(uint8_t op, uint32_t word) {
    return Cmd{op, 12 + ((op >> 3) & 3), word >> 16, ((word >> 12) & 0xF) + 1, word & 0xFFF};
}
int main() {
    for (uint32_t id = 0; id < 8; id++) {
        for (uint8_t type = 0; type < 2; type++) {
            Cmd d = MakeTex(4, id, type);
            uint32_t word = (4u << 16) | (((type == 1) ? 7u : 11u) << 12) | d.xfAddr;
            Cmd f = Unpack(0x30, word);
            if (d.op != f.op || d.array != f.array || d.index != f.index || d.size != f.size ||
                d.xfAddr != f.xfAddr)
                return Fail("tex");
        }
        Cmd d = MakeLight(9, (uint8_t)id);
        uint32_t word = (9u << 16) | (15u << 12) | d.xfAddr;
        Cmd f = Unpack(0x38, word);
        if (d.op != f.op || d.array != f.array || d.index != f.index || d.size != f.size ||
            d.xfAddr != f.xfAddr)
            return Fail("light");
    }
    std::printf("scr_a93_direct_fifo_equivalence_test OK\n");
    return 0;
}
