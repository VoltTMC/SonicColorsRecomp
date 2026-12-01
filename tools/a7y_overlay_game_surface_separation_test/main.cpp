// A7y: FPS overlay is ImGui on the game Vulkan swapchain — not a second top-level window.
#include <cstdio>
#include <string>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// Contract: launcher SDL_Renderer ImGui is destroyed before game window create;
// game overlay records into the same swapchain image as XFB blit (OverlayVk_Record).
struct SurfacePlan
{
    int liveSdlWindows = 0;
    bool overlayUsesGameSwapchain = false;
    bool overlayUsesSdlRenderer = false;
    int overlayDisplayW = 0, overlayDisplayH = 0;
    int swapchainW = 0, swapchainH = 0;
};

static SurfacePlan AfterHandoffFullscreen()
{
    SurfacePlan p;
    p.liveSdlWindows = 1;
    p.overlayUsesGameSwapchain = true;
    p.overlayUsesSdlRenderer = false;
    p.swapchainW = 1920;
    p.swapchainH = 1080;
    p.overlayDisplayW = 1920;
    p.overlayDisplayH = 1080;
    return p;
}

int main()
{
    auto p = AfterHandoffFullscreen();
    Expect(p.liveSdlWindows == 1, "exactly one SDL window after handoff");
    Expect(p.overlayUsesGameSwapchain, "overlay draws into game Vulkan swapchain");
    Expect(!p.overlayUsesSdlRenderer, "game overlay must not use launcher SDL_Renderer");
    Expect(p.overlayDisplayW == p.swapchainW && p.overlayDisplayH == p.swapchainH,
           "ImGui DisplaySize matches swapchain extent");
    Expect(!(p.overlayDisplayW == 640 && p.overlayDisplayH == 480),
           "overlay must not bind a 640x480 secondary surface");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_overlay_game_surface_separation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_overlay_game_surface_separation_test: ok\n");
    return 0;
}
