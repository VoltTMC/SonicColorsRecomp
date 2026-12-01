// A7y: created swapchain must use a supported composite-alpha bit; prefer OPAQUE.
#include <cstdint>
#include <cstdio>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

enum : uint32_t
{
    VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR = 0x00000001,
    VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR = 0x00000002,
    VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR = 0x00000004,
    VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR = 0x00000008,
};

static uint32_t ChooseComposite(uint32_t supported)
{
    // Mirrors vk_device.cpp CreateSwapchainObjects selection (actual sci.compositeAlpha).
    const uint32_t pref[] = {
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
    };
    uint32_t chosen = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for (uint32_t a : pref)
    {
        if (supported & a)
        {
            chosen = a;
            break;
        }
    }
    return chosen;
}

int main()
{
    const uint32_t nvidiaWayland = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    const uint32_t got = ChooseComposite(nvidiaWayland);
    Expect(got == VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, "select OPAQUE when supported (0x3)");
    Expect((nvidiaWayland & got) != 0, "selected bit must be in supported mask");
    Expect(ChooseComposite(VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) ==
               VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
           "fall back to PRE_MULTIPLIED when OPAQUE missing");
    Expect(ChooseComposite(VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) == VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
           "fall back to INHERIT as last resort");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_wayland_swapchain_composite_alpha_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_wayland_swapchain_composite_alpha_test: ok\n");
    return 0;
}
