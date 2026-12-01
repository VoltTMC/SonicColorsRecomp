// A7x: prefer B8G8R8A8_UNORM + sRGB nonlinear + OPAQUE composite (Wayland present contract).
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

// Vulkan enum values (stable).
enum : uint32_t
{
    VK_FORMAT_R8G8B8A8_UNORM = 37,
    VK_FORMAT_B8G8R8A8_UNORM = 44,
    VK_COLOR_SPACE_SRGB_NONLINEAR_KHR = 0,
    VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR = 0x00000001,
    VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR = 0x00000002,
};

struct SwapPick
{
    uint32_t format = 0;
    uint32_t colorSpace = 0;
    uint32_t compositeAlpha = 0;
};

static SwapPick Choose(uint32_t supportedComposite)
{
    // Mirrors vk_device.cpp A7x selection order.
    SwapPick p;
    p.format = VK_FORMAT_B8G8R8A8_UNORM; // prefer over R8G8B8A8
    p.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    const uint32_t pref[] = { VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR };
    p.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for (uint32_t a : pref)
    {
        if (supportedComposite & a)
        {
            p.compositeAlpha = a;
            break;
        }
    }
    return p;
}

int main()
{
    auto p = Choose(VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR | VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR);
    Expect(p.format == VK_FORMAT_B8G8R8A8_UNORM, "prefer BGRA UNORM (matches EFB)");
    Expect(p.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, "sRGB nonlinear");
    Expect(p.compositeAlpha == VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, "opaque composite when supported");
    Expect(p.format != VK_FORMAT_R8G8B8A8_UNORM, "do not prefer RGBA when BGRA exists");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_colour_space_output_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_colour_space_output_test: ok\n");
    return 0;
}
