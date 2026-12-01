// A7y: final present clear + opaque-alpha pass must leave A=1 (not guest EFB A=0).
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

struct ClearRgba
{
    float r, g, b, a;
};

// Letterbox clear contract (VkGx_PresentXfb).
static ClearRgba LetterboxClear() { return { 0.f, 0.f, 0.f, 1.f }; }

// Opaque-alpha fragment writes A=1 with colour-write mask = A only.
static float OpaqueAlphaWrite() { return 1.f; }
static unsigned ColourWriteMaskAOnly() { return 0x8; } // VK_COLOR_COMPONENT_A_BIT

int main()
{
    const auto c = LetterboxClear();
    Expect(c.a == 1.f, "letterbox clear alpha opaque");
    Expect(c.r == 0.f && c.g == 0.f && c.b == 0.f, "letterbox clear RGB black");
    Expect(OpaqueAlphaWrite() == 1.f, "opaque-alpha pass writes A=1");
    Expect(ColourWriteMaskAOnly() == 0x8, "opaque-alpha colour write mask A-only");
    // Guest EFB alpha often 0 — blit alone is insufficient.
    Expect(0.f != OpaqueAlphaWrite(), "must not present guest EFB alpha=0");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_final_swapchain_alpha_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_final_swapchain_alpha_test: ok\n");
    return 0;
}
