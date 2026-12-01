// A7x: fullscreen letterbox must fill the swapchain (not stamp 640×480 at 0,0).
#include "../../runtime/gx/present_layout.h"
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
    auto lb = Present_ComputeLetterbox(1920, 1080, true, false);
    Expect(Near(lb.x, 0) && Near(lb.y, 0), "fullscreen letterbox origin");
    Expect(Near(lb.w, 1920) && Near(lb.h, 1080), "fullscreen letterbox fills 1920x1080");
    Expect(!(Near(lb.w, 640) && Near(lb.h, 480)), "must not leave a 640x480 destination");

    auto win = Present_ComputeLetterbox(1912, 1040, true, false);
    // 1912×1040 is wider than 16:9 → pillarboxed height fill, not a 640×480 stamp.
    Expect(Near(win.h, 1040) && win.w > 1800 && win.w < 1912, "windowed 16:9 pillarbox fills height");
    Expect(!(Near(win.w, 640) && Near(win.h, 480)), "windowed path not a 640x480 stamp");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_fullscreen_render_submission_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_fullscreen_render_submission_test: ok\n");
    return 0;
}
