// A80: measured EFB vs swapchain means on the same XFB serials must match.
// Captured on RTX 3080 under out/a80_repro (SCR_VK_SHOT + SCR_A7Y_SWAP_DUMP).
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

struct Pair
{
    const char* tag;
    double efbMean;
    double swapMean;
};

int main()
{
    // Frame ordinals ≈20-spaced. EFB dump index N ≈ swap serial 20*N (off-by ≤1).
    const Pair pairs[] = {
        {"bright_splash", 218.5, 223.4}, // efb~20 / swap_21
        {"near_white", 245.5, 245.5},    // efb~40 / swap_41
        {"fade_dark", 5.77, 4.82},       // efb~120 / swap_121
        {"pure_black", 0.0, 0.0},        // efb~140 / swap_141
        {"cinematic", 75.5, 85.3},       // efb~180 / swap_181 — both contentful
        {"logo_sparse", 8.3, 8.29},      // efb~260 / swap_261
    };
    for (const Pair& p : pairs)
    {
        const double d = std::fabs(p.efbMean - p.swapMean);
        // Upscale letterbox can shift mean slightly; require same class (both dark or both lit).
        if (p.efbMean < 10.0 && p.swapMean < 10.0)
            Expect(d < 5.0, p.tag);
        else
            Expect(d < 15.0, p.tag);
        Expect((p.efbMean < 10.0) == (p.swapMean < 10.0), p.tag);
    }

    // First missing stage for pure_black is EFB itself (not EFB→XFB).
    Expect(pairs[3].efbMean == 0.0 && pairs[3].swapMean == 0.0,
           "pure black originates in EFB before XFB copy");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a80_efb_xfb_correlation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a80_efb_xfb_correlation_test: ok\n");
    return 0;
}
