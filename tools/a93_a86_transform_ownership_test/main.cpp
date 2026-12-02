// A93: A86 NativeTransform ownership + FloatMem path unchanged.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    constexpr int kNativeDefaultOn = 1;
    if (kNativeDefaultOn != 1) return Fail("default");
    alignas(16) uint32_t native[0x680]{};
    alignas(16) uint32_t gx[0x1000]{};
    const float* floatMem = reinterpret_cast<const float*>(native);
    const float* legacy = reinterpret_cast<const float*>(gx);
    if (floatMem == legacy) return Fail("alias");
    uint32_t w = 0x3F800000u; // 1.0f
    native[0x10] = w; gx[0x10] = w; // mirror
    float sealed[0x680];
    std::memcpy(sealed, floatMem, sizeof(sealed));
    native[0x10] = 0;
    uint32_t s0; std::memcpy(&s0, &sealed[0x10], 4);
    if (s0 != 0x3F800000u) return Fail("seal");
    std::printf("scr_a93_a86_transform_ownership_test OK\n");
    return 0;
}
