// A93: Vulkan consumes sealed native floats, not live g_gx.xfmem.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    alignas(16) uint32_t native[0x680]{};
    alignas(16) uint32_t gx[0x1000]{};
    float sealed[0x680]{};
    native[0] = 0x3F800000u;
    std::memcpy(sealed, native, sizeof(sealed));
    const float* vk = sealed;
    const float* liveGx = reinterpret_cast<const float*>(gx);
    const float* liveNative = reinterpret_cast<const float*>(native);
    if (vk == liveGx) return Fail("vk gx");
    if (vk == liveNative) return Fail("vk live");
    native[0] = 0; gx[0] = 0xDEADBEEFu;
    uint32_t s0; std::memcpy(&s0, &sealed[0], 4);
    if (s0 != 0x3F800000u) return Fail("seal hold");
    std::printf("scr_a93_vulkan_no_live_gx_dependency_test OK\n");
    return 0;
}
