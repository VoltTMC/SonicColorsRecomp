// A7y: swapchain format/colour-space pair must match EFB blit + sRGB nonlinear.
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
    VK_FORMAT_R8G8B8A8_UNORM = 37,
    VK_FORMAT_B8G8R8A8_UNORM = 44,
    VK_FORMAT_B8G8R8A8_SRGB = 50,
    VK_COLOR_SPACE_SRGB_NONLINEAR_KHR = 0,
};

struct SurfaceFormat
{
    uint32_t format;
    uint32_t colorSpace;
};

static SurfaceFormat Pick(const SurfaceFormat* list, int n)
{
    // Mirrors vk_device.cpp: prefer BGRA UNORM + sRGB nonlinear, then RGBA UNORM.
    for (int i = 0; i < n; i++)
        if (list[i].format == VK_FORMAT_B8G8R8A8_UNORM &&
            list[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            return list[i];
    for (int i = 0; i < n; i++)
        if (list[i].format == VK_FORMAT_R8G8B8A8_UNORM &&
            list[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
            return list[i];
    return list[0];
}

int main()
{
    const SurfaceFormat wayland[] = {
        { VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
        { VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
        { VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
    };
    auto p = Pick(wayland, 3);
    Expect(p.format == VK_FORMAT_B8G8R8A8_UNORM, "prefer BGRA UNORM (EFB match, no double gamma)");
    Expect(p.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, "sRGB nonlinear colour space");
    Expect(p.format != VK_FORMAT_B8G8R8A8_SRGB, "avoid SRGB format with nonlinear space (double gamma)");

    const SurfaceFormat rgbaOnly[] = {
        { VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR },
    };
    auto r = Pick(rgbaOnly, 1);
    Expect(r.format == VK_FORMAT_R8G8B8A8_UNORM, "RGBA fallback when BGRA absent");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_final_swapchain_colour_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_final_swapchain_colour_test: ok\n");
    return 0;
}
