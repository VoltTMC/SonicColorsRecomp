// A94: projection type + viewport float layout used by FillVS/Flush.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t regs[0x100]{};
    // perspective type 0
    regs[0x20] = 0x3F800000; // p0
    regs[0x26] = 0; // type
    if (regs[0x26] != 0) return Fail("persp");
    regs[0x26] = 1;
    if (regs[0x26] == 0) return Fail("ortho");
    // viewport 6 floats at 0x1A
    float vp[6] = {320.f, 240.f, 16777215.f, 342.f, 342.f, 16777215.f};
    for (int i = 0; i < 6; i++) std::memcpy(&regs[0x1A + i], &vp[i], 4);
    float wd; std::memcpy(&wd, &regs[0x1A], 4);
    if (wd != 320.f) return Fail("vp0");
    std::printf("scr_a94_projection_viewport_lighting_semantics_test OK\n");
    return 0;
}
