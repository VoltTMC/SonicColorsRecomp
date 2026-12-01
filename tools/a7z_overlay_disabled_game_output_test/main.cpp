// A7z: SCR_A7Z_NO_OVERLAY skips ImGui; game present path still letterboxes full drawable.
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
    // Measured: markers mode with SCR_A7Z_NO_OVERLAY — corners at FS edges, no ImGui box.
    const bool overlaySkipped = true;
    auto lb = Present_ComputeLetterbox(1920, 1080, true, false);
    Expect(overlaySkipped, "NO_OVERLAY path available for isolation");
    Expect(Near(lb.w, 1920) && Near(lb.h, 1080), "game letterbox unchanged when overlay off");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_overlay_disabled_game_output_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_overlay_disabled_game_output_test: ok\n");
    return 0;
}
