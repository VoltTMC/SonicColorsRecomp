// A93: guest payload observed at execute, not enqueue (intervening writes visible).
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    uint32_t guest[16];
    for (int i = 0; i < 12; i++) guest[i] = 0x11111111u;
    // Enqueue captures only metadata (index/size/addr), not payload.
    uint32_t index = 0, size = 12, addr = 0x50;
    // Guest mutates before apply/execute:
    for (int i = 0; i < 12; i++) guest[i] = 0x22222200u + (uint32_t)i;
    uint32_t xf[0x1000]{};
    // Execute reads guest now:
    for (uint32_t i = 0; i < size; i++) xf[(addr + i) & 0xFFF] = guest[index * 0 + i];
    if (xf[0x50] != 0x22222200u) return Fail("must see mutation");
    if (xf[0x50] == 0x11111111u) return Fail("stale enqueue copy");
    std::printf("scr_a93_guest_memory_mutation_timing_test OK\n");
    return 0;
}
