// A7z: letterbox + swapchain extent use drawable pixels, not a cached 640×480.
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
    auto e = Scr_ChooseSwapchainExtent(1920, 1080, 1, 1, 7680, 4320, 1920, 1080);
    Expect(e.width == 1920 && e.height == 1080, "FS drawable 1920x1080");
    auto lb = Present_ComputeLetterbox((float)e.width, (float)e.height, true, false);
    Expect(Near(lb.x, 0) && Near(lb.y, 0) && Near(lb.w, 1920) && Near(lb.h, 1080),
           "letterbox fills drawable");
    Expect(!(Near(lb.w, 640) && Near(lb.h, 480)), "letterbox is not guest VI sized");

    // Dual-monitor primary at (0,0); secondary at (1920,0) — extents remain per-output.
    auto e2 = Scr_ChooseSwapchainExtent(1920, 1080, 1, 1, 7680, 4320, 1912, 1040);
    Expect(e2.width == 1920 && e2.height == 1080, "WSI currentExtent wins over windowed client");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_fullscreen_drawable_coordinate_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_fullscreen_drawable_coordinate_test: ok\n");
    return 0;
}
