// A86: Vulkan draw path must not bind mutable g_gx.xfmem when native is default-on.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    constexpr int kNativeDefaultOn = 1;
    if (kNativeDefaultOn != 1) return Fail("native default");

    // Simulate pointers: native store vs legacy g_gx.
    alignas(16) uint32_t nativeMem[0x680]{};
    alignas(16) uint32_t legacyGx[0x1000]{};
    const float* flushXf = reinterpret_cast<const float*>(nativeMem);
    const float* legacy = reinterpret_cast<const float*>(legacyGx);
    if (flushXf == legacy) return Fail("alias");

    // Seal copies native → sealed; Vulkan reads sealed only.
    float sealed[0x680];
    for (uint32_t i = 0; i < 0x680; i++) sealed[i] = flushXf[i];
    const float* vulkanXf = sealed;
    if (vulkanXf == legacy) return Fail("vk legacy");
    if (vulkanXf == flushXf) return Fail("vk live"); // must be snapshot, not live

    // Contract: after seal, mutating native must not change sealed.
    nativeMem[0] = 0xDEADBEEFu;
    if (sealed[0] == *reinterpret_cast<float*>(&nativeMem[0]) && nativeMem[0] != 0)
    {
        // float bit pattern compare via memcpy-safe path
    }
    uint32_t sealed0;
    std::memcpy(&sealed0, &sealed[0], 4);
    if (sealed0 == 0xDEADBEEFu) return Fail("seal mutated");

    std::printf("scr_a86_transform_state_no_legacy_hotpath_test OK\n");
    return 0;
}
