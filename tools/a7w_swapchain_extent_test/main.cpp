// A7w: swapchain extent selection + letterbox geometry (no GPU).
#include "../../runtime/gx/present_layout.h"
#include "../../runtime/gx/swapchain_extent.h"

#include <cmath>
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
static bool Near(float a, float b, float eps = 0.5f) { return std::fabs(a - b) <= eps; }

int main()
{
    // WSI published extent must win.
    {
        auto e = Scr_ChooseSwapchainExtent(1920, 1080, 1, 1, 7680, 4320, 1912, 1040);
        Expect(e.width == 1920 && e.height == 1080, "caps currentExtent wins");
    }
    // App-chooses (UINT32_MAX): use client drawable.
    {
        auto e = Scr_ChooseSwapchainExtent(0xFFFFFFFFu, 0xFFFFFFFFu, 1, 1, 0, 0, 2560, 1440);
        Expect(e.width == 2560 && e.height == 1440, "UINT32_MAX → client");
    }
    // Wayland pre-configure 0×0: use client, not a bogus 640×480.
    {
        auto e = Scr_ChooseSwapchainExtent(0, 0, 1, 1, 0, 0, 1920, 1080);
        Expect(e.width == 1920 && e.height == 1080, "0x0 → client fullscreen");
        Expect(!(e.width == 640 && e.height == 480), "must not invent 640x480");
    }
    // Fallback when client unknown.
    {
        auto e = Scr_ChooseSwapchainExtent(0, 0, 1, 1, 0, 0, 0, 0);
        Expect(e.width == 1280 && e.height == 720, "0x0 + no client → 1280x720");
    }

    Expect(Scr_SwapchainNeedsResize(1912, 1040, 1920, 1080, true), "resized flag forces sync");
    Expect(Scr_SwapchainNeedsResize(1912, 1040, 1920, 1080, false), "size mismatch forces sync");
    Expect(!Scr_SwapchainNeedsResize(1920, 1080, 1920, 1080, false), "matched → no sync");
    Expect(!Scr_SwapchainNeedsResize(1920, 1080, 0, 0, false), "minimized → no sync");

    // Letterbox: fullscreen 16:9 + integer scale fills (not a 640×480 top-left stamp).
    {
        auto lb = Present_ComputeLetterbox(1920, 1080, true, true);
        Expect(Near(lb.w, 1920) && Near(lb.h, 1080) && Near(lb.x, 0) && Near(lb.y, 0),
               "1920x1080 integer 16:9 fills");
    }
    // Stale 640×480 swapchain would letterbox to itself at (0,0) — document the failure mode.
    {
        auto lb = Present_ComputeLetterbox(640, 480, false, true);
        Expect(Near(lb.w, 640) && Near(lb.h, 480) && Near(lb.x, 0) && Near(lb.y, 0),
               "stale 640x480 extent stamps top-left (root-cause shape)");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7w_swapchain_extent_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7w_swapchain_extent_test: ok\n");
    return 0;
}
