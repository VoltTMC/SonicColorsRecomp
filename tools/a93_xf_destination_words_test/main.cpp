// A93: exact destination XF ranges for tex/light (distinct from pos/nrm).
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

static uint32_t TexAddr(uint32_t texIdx) {
    if (texIdx < 0x40u) return (texIdx << 2) & 0xFFF;
    return (0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF;
}
static uint32_t LightAddr(uint8_t lit) {
    return (0x600u | ((uint32_t)(lit & 7u) << 4)) & 0xFFF;
}
int main() {
    if (TexAddr(0) != 0) return Fail("tex0");
    if (TexAddr(1) != 4) return Fail("tex1");
    if (TexAddr(0x3F) != 0xFC) return Fail("tex3f");
    if (TexAddr(0x40) != 0x500) return Fail("dtt0");
    if (TexAddr(0x41) != 0x504) return Fail("dtt1");
    if (LightAddr(0) != 0x600) return Fail("l0");
    if (LightAddr(1) != 0x610) return Fail("l1");
    if (LightAddr(7) != 0x670) return Fail("l7");
    // 12-word tex at 0 must not touch light bank
    uint32_t xf[0x1000]{};
    for (uint32_t i = 0; i < 12; i++) xf[TexAddr(0) + i] = 1;
    if (xf[0x600] != 0) return Fail("tex/light collide");
    // Light 16 words
    for (uint32_t i = 0; i < 16; i++) xf[LightAddr(0) + i] = 2;
    if (xf[0x60F] != 2 || xf[0x610] != 0) return Fail("light span");
    std::printf("scr_a93_xf_destination_words_test OK\n");
    return 0;
}
