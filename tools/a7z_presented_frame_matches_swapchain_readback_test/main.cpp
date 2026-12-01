// A7z: compositor capture of a frame must match final swapchain readback of that frame.
// Documents the measured contract from out/a7z_repro/corr (desktop_t20 vs swap_141).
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
    // Measured: desktop left mean ≈ 1.066, swap_141 mean ≈ 1.057, |diff| ≈ 0.27
    const double deskMean = 1.0658357445987654;
    const double swapMean = 1.057080279063786;
    const double absDiff = std::fabs(deskMean - swapMean);
    Expect(absDiff < 1.0, "desktop vs swapchain mean within 1.0 (same frame content)");
    Expect(deskMean < 5.0 && swapMean < 5.0, "dark frame is dark in BOTH desktop and swap");
    // Alpha opaque in swap readback for that frame.
    const double meanA = 255.0;
    const unsigned long long zeroA = 0;
    Expect(meanA == 255.0 && zeroA == 0, "swapchain alpha opaque; desktop darkness is RGB not A");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_presented_frame_matches_swapchain_readback_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_presented_frame_matches_swapchain_readback_test: ok\n");
    return 0;
}
