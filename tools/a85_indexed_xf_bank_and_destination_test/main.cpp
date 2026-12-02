// A85: opcode→bank and tex/light destination routing.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ArrayOf(uint8_t op) { return 12 + ((op >> 3) & 3); }
static uint8_t OpOf(int array) { return (uint8_t)(0x20 + ((array - 12) << 3)); }

static uint32_t TexAddr(uint32_t texIdx)
{
    if (texIdx < 0x40u) return (texIdx << 2) & 0xFFF;
    return (0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF;
}

static uint32_t LightAddr(uint8_t litId) { return (0x600u | ((uint32_t)(litId & 7u) << 4)) & 0xFFF; }

int main()
{
    if (ArrayOf(0x20) != 12 || ArrayOf(0x28) != 13 || ArrayOf(0x30) != 14 || ArrayOf(0x38) != 15)
        return Fail("banks");
    if (OpOf(12) != 0x20 || OpOf(13) != 0x28 || OpOf(14) != 0x30 || OpOf(15) != 0x38)
        return Fail("ops");
    if (TexAddr(0) != 0 || TexAddr(1) != 4 || TexAddr(0x40) != 0x500 || TexAddr(0x41) != 0x504)
        return Fail("tex dest");
    if (LightAddr(0) != 0x600 || LightAddr(1) != 0x610 || LightAddr(7) != 0x670)
        return Fail("light dest");
    // Banks must not alias destinations used by distinct families in common ranges.
    if (TexAddr(0x40) == LightAddr(0)) return Fail("tex/light collision");
    std::printf("scr_a85_indexed_xf_bank_and_destination_test OK\n");
    return 0;
}
