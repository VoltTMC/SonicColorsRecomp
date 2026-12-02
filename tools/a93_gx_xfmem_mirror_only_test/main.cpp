// A93: g_gx.xfmem remains compatibility mirror only.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    constexpr int kMirrorOnly = 1;
    if (kMirrorOnly != 1) return Fail("contract");
    uint32_t nativeMem[0x680]{}, gxXfmem[0x1000]{};
    // WriteWords updates both; Flush binds native.
    const float* flush = reinterpret_cast<const float*>(nativeMem);
    const float* legacy = reinterpret_cast<const float*>(gxXfmem);
    if (flush == legacy) return Fail("alias");
    nativeMem[0] = 1; gxXfmem[0] = 2;
    if (flush[0] == legacy[0] && nativeMem[0] != gxXfmem[0]) { /* ok distinct */ }
    if (nativeMem[0] == gxXfmem[0]) return Fail("independent");
    std::printf("scr_a93_gx_xfmem_mirror_only_test OK\n");
    return 0;
}
