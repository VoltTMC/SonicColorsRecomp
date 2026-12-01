// A7w: fullscreen / resize → swapchain sync contract (no GPU).
#include "../../runtime/gx/swapchain_extent.h"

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

// Mirrors Window_TakeResized + Vk_SyncSwapchainToWindow decision without SDL/Vulkan.
struct FakeWindow
{
    int pixelW = 0, pixelH = 0;
    bool resized = false;
    bool TakeResized()
    {
        bool r = resized;
        resized = false;
        return r;
    }
};

static bool SyncWouldRecreate(uint32_t extentW, uint32_t extentH, FakeWindow& w)
{
    if (!w.TakeResized()) return false;
    if (w.pixelW < 1 || w.pixelH < 1) return false;
    return extentW != (uint32_t)w.pixelW || extentH != (uint32_t)w.pixelH;
}

int main()
{
    // Boot: windowed create then fullscreen settle.
    FakeWindow w;
    w.pixelW = 1912;
    w.pixelH = 1040;
    uint32_t extentW = 1912, extentH = 1040;
    Expect(!SyncWouldRecreate(extentW, extentH, w), "no flag → no recreate");

    // Fullscreen applied; PIXEL_SIZE_CHANGED sets resized.
    w.pixelW = 1920;
    w.pixelH = 1080;
    w.resized = true;
    Expect(SyncWouldRecreate(extentW, extentH, w), "fullscreen settle recreates");
    Expect(!w.resized, "TakeResized consumes flag");
    // After recreate:
    extentW = 1920;
    extentH = 1080;
    Expect(!SyncWouldRecreate(extentW, extentH, w), "stable fullscreen → no recreate");

    // F11 back to windowed.
    w.pixelW = 1912;
    w.pixelH = 1040;
    w.resized = true;
    Expect(SyncWouldRecreate(extentW, extentH, w), "leave fullscreen recreates");
    extentW = 1912;
    extentH = 1040;

    // Helper: Scr_Choose after settle uses new caps.
    {
        auto e = Scr_ChooseSwapchainExtent(1920, 1080, 1, 1, 7680, 4320, 1920, 1080);
        Expect(e.width == 1920 && e.height == 1080, "post-fullscreen caps extent");
    }
    // Stale pre-fullscreen caps with unknown client still trusts caps (WSI rule).
    {
        auto e = Scr_ChooseSwapchainExtent(1912, 1040, 1, 1, 7680, 4320, 0, 0);
        Expect(e.width == 1912 && e.height == 1040, "caps trusted when client unknown");
    }

    Expect(Scr_SwapchainNeedsResize(1912, 1040, 1920, 1080, true), "needs-resize helper");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7w_fullscreen_resize_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7w_fullscreen_resize_test: ok\n");
    return 0;
}
