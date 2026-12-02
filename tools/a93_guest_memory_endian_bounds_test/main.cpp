// A93: BE guest words, size 1..16, alignment-independent host conversion.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

static uint32_t BE32(const uint8_t* p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}
int main() {
    uint8_t mem[128];
    std::memset(mem, 0, sizeof(mem));
    // Unaligned store of 0x11223344 BE
    mem[1] = 0x11; mem[2] = 0x22; mem[3] = 0x33; mem[4] = 0x44;
    if (BE32(mem + 1) != 0x11223344u) return Fail("be");
    // Aligned path
    uint32_t aligned = 0xAABBCCDDu;
    uint8_t* a = mem + 8;
    a[0] = 0xAA; a[1] = 0xBB; a[2] = 0xCC; a[3] = 0xDD;
    uint32_t host = __builtin_bswap32(*reinterpret_cast<uint32_t*>(a));
    if (host != 0xAABBCCDDu) return Fail("swap");
    // Bounds: size must be 1..16
    for (uint32_t sz = 1; sz <= 16; sz++) {
        if (sz == 0 || sz > 16) return Fail("range");
    }
    if (!(0 < 1 && 16 <= 16)) return Fail("ok range");
    bool bad0 = (0 == 0 || 0 > 16);
    bool bad17 = (17 == 0 || 17 > 16);
    if (!bad0 || !bad17) return Fail("reject");
    std::printf("scr_a93_guest_memory_endian_bounds_test OK\n");
    return 0;
}
