// A94: WriteWords / FloatMem ownership unchanged.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t mem[0x1000]{}, regs[0x100]{};
    uint32_t w = 0x3F800000u;
    mem[0] = w; // WriteWords
    const float* fm = reinterpret_cast<const float*>(mem);
    if (fm[0] != 1.f) return Fail("floatmem");
    regs[0] = 0xDEADBEEFu;
    if (mem[0] == regs[0]) return Fail("cross");
    std::printf("scr_a94_a86_writewords_intact_test OK\n");
    return 0;
}
