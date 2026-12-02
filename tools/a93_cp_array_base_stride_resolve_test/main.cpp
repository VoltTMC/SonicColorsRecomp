// A93: CP_ARRAY_BASE/STRIDE resolve at apply (not enqueue).
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

struct Cmd {
    int array; uint32_t index, size, xfAddr;
    uint32_t arrayBase, stride, guestEa; uint8_t cpResolved;
};
int main() {
    uint32_t cpBase[16]{}, cpStride[16]{};
    cpBase[14] = 0xAAAAu; cpStride[14] = 48;
    cpBase[15] = 0xBBBBu; cpStride[15] = 64;
    // Enqueue-time: do not snapshot CP.
    Cmd enq{14, 2, 12, 0x10, 0, 0, 0, 0};
    // Later FIFO changes CP before apply.
    cpBase[14] = 0x2000; cpStride[14] = 48;
    // Apply-time resolve:
    Cmd c = enq;
    c.arrayBase = cpBase[c.array];
    c.stride = cpStride[c.array];
    c.guestEa = c.arrayBase + c.index * c.stride;
    c.cpResolved = 1;
    if (c.arrayBase != 0x2000) return Fail("base");
    if (c.stride != 48) return Fail("stride");
    if (c.guestEa != 0x2000 + 2 * 48) return Fail("ea");
    // Light bank distinct
    Cmd L{15, 1, 16, 0x600, 0, 0, 0, 0};
    cpBase[15] = 0x9000; cpStride[15] = 64;
    L.arrayBase = cpBase[15]; L.stride = cpStride[15];
    L.guestEa = L.arrayBase + L.index * L.stride; L.cpResolved = 1;
    if (L.guestEa != 0x9000 + 64) return Fail("light resolve");
    std::printf("scr_a93_cp_array_base_stride_resolve_test OK\n");
    return 0;
}
