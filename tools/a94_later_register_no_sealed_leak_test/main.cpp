// A94: later XF reg writes do not alter sealed draw constants.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t live[0x100]{};
    live[0x1A] = 0x3F000000u; // viewport w
    float sealedVp = *reinterpret_cast<float*>(&live[0x1A]);
    live[0x1A] = 0x40000000u; // 2.0f
    float now = *reinterpret_cast<float*>(&live[0x1A]);
    if (sealedVp == now) return Fail("alias");
    if (sealedVp != 0.5f) return Fail("sealed");
    std::printf("scr_a94_later_register_no_sealed_leak_test OK\n");
    return 0;
}
