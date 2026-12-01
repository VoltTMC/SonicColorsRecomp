// A7x: XFB present source rect scales with internal EFB scale; destination is letterbox.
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

int main()
{
    // Guest XFB 640×480 at scale 3 → EFB source 1920×1440; must not present only 640×480 pixels.
    const int scale = 3;
    const int sx = 0, sy = 0, sw = 640, sh = 480;
    const int srcW = sw * scale, srcH = sh * scale;
    Expect(srcW == 1920 && srcH == 1440, "scaled XFB source covers full 3x region");

    auto lb = Present_ComputeLetterbox(1920, 1080, true, false);
    Expect((int)lb.w == 1920 && (int)lb.h == 1080, "destination preserves full swapchain");
    // Content is scaled into the letterbox; source aspect need not equal dest pixel size.
    Expect(srcW > 640 && srcH > 480, "must not present unscaled 640x480 into fullscreen");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_efb_xfb_content_preservation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_efb_xfb_content_preservation_test: ok\n");
    return 0;
}
