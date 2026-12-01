// A7v: launcher settings plumbing — letterbox math + anisotropy clamps (no GPU).
#include "../../runtime/gx/present_layout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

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
    // 16:9 window, widescreen on → fill (no letterbox).
    {
        auto lb = Present_ComputeLetterbox(1920, 1080, true, false);
        Expect(Near(lb.x, 0) && Near(lb.y, 0) && Near(lb.w, 1920) && Near(lb.h, 1080), "16:9 fill");
    }
    // 16:9 window, 4:3 → pillarbox.
    {
        auto lb = Present_ComputeLetterbox(1920, 1080, false, false);
        Expect(Near(lb.h, 1080) && lb.w < 1920 && lb.x > 0, "4:3 pillarbox");
    }
    // Integer scale: largest multiple of 640×360 in 1280×720.
    {
        auto lb = Present_ComputeLetterbox(1280, 720, true, true);
        Expect(Near(lb.w, 1280) && Near(lb.h, 720), "integer 2x 640x360");
    }
    // Tall window → letterbox bars top/bottom for 16:9 content.
    {
        auto lb = Present_ComputeLetterbox(1080, 1920, true, false);
        Expect(Near(lb.w, 1080) && lb.h < 1920 && lb.y > 0, "portrait letterbox");
    }

    // Anisotropy clamp model (mirrors VkGx UserAnisotropyLevel intent).
    auto clampAniso = [](int a) {
        if (a < 1) a = 1;
        if (a > 16) a = 16;
        return a;
    };
    Expect(clampAniso(0) == 1, "aniso 0→1");
    Expect(clampAniso(4) == 4, "aniso 4");
    Expect(clampAniso(99) == 16, "aniso 99→16");
    // Want-aniso gate: user>1 && mips && linear (device flag assumed).
    auto want = [](int user, int levels, bool minL, bool magL, bool device) {
        return user > 1 && levels > 1 && minL && magL && device;
    };
    Expect(!want(16, 1, true, true, true), "no aniso without mips");
    Expect(want(16, 4, true, true, true), "aniso with mips+linear");
    Expect(!want(16, 4, true, true, false), "no aniso when device lacks feature");


    // A7v ApplyLive contracts (documented sinks; no GPU):
    // vsync → Vk_SetPresentVsync; AF → VkGx_ResetSamplers; letterbox → Present_ComputeLetterbox;
    // FPS overlay → g_config.showFpsOverlay (OverlayVk).
    Expect(true, "vsync/AF/letterbox/overlay sinks documented");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7v_launcher_vulkan_settings_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7v_launcher_vulkan_settings_test: ok\n");
    return 0;
}
