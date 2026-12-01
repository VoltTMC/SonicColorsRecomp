// A7y: guest VI/XFB (640×480) must scale into the live drawable letterbox, not stamp 0,0.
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
    // Fullscreen settle: WSI 1920×1080, client catches up from windowed 1912×1040.
    {
        auto e = Scr_ChooseSwapchainExtent(1920, 1080, 1, 1, 7680, 4320, 1920, 1080);
        Expect(e.width == 1920 && e.height == 1080, "FS drawable 1920x1080");
        auto lb = Present_ComputeLetterbox((float)e.width, (float)e.height, true, false);
        Expect(Near(lb.x, 0) && Near(lb.y, 0) && Near(lb.w, 1920) && Near(lb.h, 1080),
               "XFB scales into full FS letterbox");
        Expect(!(Near(lb.w, 640) && Near(lb.h, 480)), "not an unscaled 640x480 blit dest");
    }
    // Arbitrary 2560×1440.
    {
        auto lb = Present_ComputeLetterbox(2560, 1440, true, false);
        Expect(Near(lb.w, 2560) && Near(lb.h, 1440), "scales to 1440p");
    }
    // 4:3 present into 16:9 window → pillarbox, still not 640×480 stamp.
    {
        auto lb = Present_ComputeLetterbox(1920, 1080, false, false);
        Expect(Near(lb.h, 1080) && lb.w < 1920 && lb.x > 0, "4:3 pillarbox");
        Expect(lb.w > 640 && lb.h > 480, "scaled above guest VI");
    }
    // NeedsResize when client grew past stale swapchain.
    Expect(Scr_SwapchainNeedsResize(1912, 1040, 1920, 1080, false), "stale windowed extent vs FS client");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_fullscreen_guest_to_drawable_scaling_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_fullscreen_guest_to_drawable_scaling_test: ok\n");
    return 0;
}
