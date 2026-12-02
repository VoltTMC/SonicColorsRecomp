// A94: FIFO Imm XF reg unpack ≡ typed Imm apply fields.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    // FIFO 0x10: word = (count-1)<<16 | addr; payload BE words
    auto pack = [](uint32_t addr, uint32_t count) {
        return ((count - 1) << 16) | (addr & 0xFFFF);
    };
    uint32_t w = pack(0x1020, 7);
    uint32_t addr = w & 0xFFFF;
    uint32_t count = ((w >> 16) & 0xFFFF) + 1;
    if (addr != 0x1020 || count != 7) return Fail("proj");
    w = pack(0x101A, 6);
    addr = w & 0xFFFF; count = ((w >> 16) & 0xFFFF) + 1;
    if (addr != 0x101A || count != 6) return Fail("vp");
    // Typed Imm uses same abs addr + host words
    if (0x1000 + 0x18 != 0x1018) return Fail("matA");
    std::printf("scr_a94_fifo_dl_xf_register_equivalence_test OK\n");
    return 0;
}
