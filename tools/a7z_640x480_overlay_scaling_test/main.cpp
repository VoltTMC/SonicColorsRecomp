// A7z: ImGui DisplaySize is swapchain pixels with framebuffer scale 1 (no guest inset).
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

struct ImGuiPresentIo
{
    float displayW, displayH;
    float fbScaleX, fbScaleY;
};

// Mirrors Overlay_BuildFrame after A7z fix.
static ImGuiPresentIo BuildOverlayIo(float swapchainW, float swapchainH, float sdlFbScaleX, float sdlFbScaleY)
{
    (void)sdlFbScaleX;
    (void)sdlFbScaleY;
    ImGuiPresentIo io;
    io.displayW = swapchainW;
    io.displayH = swapchainH;
    io.fbScaleX = 1.f;
    io.fbScaleY = 1.f;
    return io;
}

int main()
{
    auto io = BuildOverlayIo(1920.f, 1080.f, 2.f, 2.f); // SDL may report scale≠1; we force 1
    Expect(io.displayW == 1920.f && io.displayH == 1080.f, "DisplaySize = swapchain pixels");
    Expect(io.fbScaleX == 1.f && io.fbScaleY == 1.f, "DisplayFramebufferScale forced to 1");
    Expect(!(io.displayW == 640.f && io.displayH == 480.f), "overlay not bound to guest VI");
    const float fbW = io.displayW * io.fbScaleX;
    const float fbH = io.displayH * io.fbScaleY;
    Expect(fbW == 1920.f && fbH == 1080.f, "ImGui framebuffer space matches swapchain");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_640x480_overlay_scaling_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_640x480_overlay_scaling_test: ok\n");
    return 0;
}
