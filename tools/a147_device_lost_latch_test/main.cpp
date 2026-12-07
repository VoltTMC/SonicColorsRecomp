// A147: the first VK_ERROR_DEVICE_LOST is recorded once. Later -4 results are the latch.
#include "render/vulkan/device_lost_latch.h"

#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    VkDeviceLostLatch latch;
    if (latch.Note(0, "ok")) return Fail("success is not lost");
    if (latch.Note(-5, "other")) return Fail("other result");
    if (latch.lost) return Fail("latched early");
    if (!latch.Note(-4, "Vk_SubmitPresent")) return Fail("first");
    if (!latch.lost || latch.result != -4) return Fail("stored");
    if (!latch.where || std::strcmp(latch.where, "Vk_SubmitPresent") != 0) return Fail("where");
    if (latch.Note(-4, "later draw")) return Fail("second must not be first");
    if (std::strcmp(latch.where, "Vk_SubmitPresent") != 0) return Fail("where overwritten");

    // The Tropical Resort fault copy: x=290 w=352 on a 640-wide EFB (right edge 642).
    int x = 290, y = 220, w = 352, h = 196;
    if (!A147ClampGuestRect(640, 528, x, y, w, h)) return Fail("clamp empty");
    if (x != 290 || y != 220 || w != 350 || h != 196) return Fail("overflow clamp");
    x = 0; y = 0; w = 640; h = 480;
    if (!A147ClampGuestRect(640, 528, x, y, w, h) || w != 640 || h != 480) return Fail("inside");
    x = -4; y = 0; w = 16; h = 8;
    if (!A147ClampGuestRect(640, 528, x, y, w, h) || x != 0 || w != 12) return Fail("neg");
    x = 700; y = 0; w = 10; h = 10;
    if (A147ClampGuestRect(640, 528, x, y, w, h)) return Fail("past end");
    int x0 = 290, y0 = 220, x1 = 642, y1 = 416;
    A147ClampPixelSpan(640, 528, x0, y0, x1, y1);
    if (x0 != 290 || y0 != 220 || x1 != 640 || y1 != 416) return Fail("clear span");

    std::printf("scr_a147_device_lost_latch_test OK\n");
    return 0;
}
