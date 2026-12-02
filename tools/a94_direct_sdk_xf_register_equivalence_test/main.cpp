// A94: typed Imm XF reg path same destination as FIFO.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    struct Cmd { uint32_t addr, count; };
    Cmd typed{0x100E, 4}; // COLOR0..ALPHA1
    uint32_t fifoWord = ((4 - 1) << 16) | 0x100E;
    Cmd fifo{fifoWord & 0xFFFF, ((fifoWord >> 16) & 0xFFFF) + 1};
    if (typed.addr != fifo.addr || typed.count != fifo.count) return Fail("eq");
    std::printf("scr_a94_direct_sdk_xf_register_equivalence_test OK\n");
    return 0;
}
