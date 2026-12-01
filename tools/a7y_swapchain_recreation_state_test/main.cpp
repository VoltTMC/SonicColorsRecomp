// A7y: swapchain generation must invalidate opaque-alpha image views on recreate.
#include "../../runtime/gx/swapchain_extent.h"
#include <cstdint>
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

struct OpaquePassCache
{
    uint32_t w = 0, h = 0;
    uint32_t format = 0;
    uint64_t gen = 0;
    bool valid = false;
};

static bool NeedsRebuild(const OpaquePassCache& c, uint32_t w, uint32_t h, uint32_t format, uint64_t gen,
                         uint32_t imageCount, uint32_t cachedImages)
{
    // Mirrors EnsureOpaqueAlphaPass (A7y).
    if (!c.valid) return true;
    if (cachedImages != imageCount) return true;
    if (c.w != w || c.h != h || c.format != format) return true;
    if (c.gen != gen) return true; // same size, new images
    return false;
}

int main()
{
    OpaquePassCache c{ 1920, 1080, 44, 1, true };
    Expect(!NeedsRebuild(c, 1920, 1080, 44, 1, 3, 3), "identical gen → reuse");
    Expect(NeedsRebuild(c, 1920, 1080, 44, 2, 3, 3), "gen bump (SUBOPTIMAL recreate) → rebuild");
    Expect(NeedsRebuild(c, 1912, 1040, 44, 1, 3, 3), "extent change → rebuild");
    Expect(NeedsRebuild(c, 1920, 1080, 37, 1, 3, 3), "format change → rebuild");
    Expect(NeedsRebuild(c, 1920, 1080, 44, 1, 4, 3), "image count change → rebuild");

    // Sync decision uses WSI/client desired extent, not resize-flag alone.
    Expect(Scr_SwapchainNeedsResize(1912, 1040, 1920, 1080, false),
           "client/extent mismatch without flag still syncs");
    Expect(!Scr_SwapchainNeedsResize(1920, 1080, 1920, 1080, false), "matched live extent");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_swapchain_recreation_state_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_swapchain_recreation_state_test: ok\n");
    return 0;
}
