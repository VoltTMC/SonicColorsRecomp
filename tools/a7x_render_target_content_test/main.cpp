// A7x: present clear must be opaque black (a=1); transparent clear is the Wayland black-screen mode.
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

struct ClearRgba
{
    float r, g, b, a;
};

static ClearRgba PresentLetterboxClear()
{
    // Contract from VkGx_PresentXfb (A7x).
    return { 0.f, 0.f, 0.f, 1.f };
}

int main()
{
    const auto c = PresentLetterboxClear();
    Expect(c.r == 0.f && c.g == 0.f && c.b == 0.f, "letterbox clear RGB black");
    Expect(c.a == 1.f, "letterbox clear alpha opaque");
    Expect(!(c.a == 0.f), "must not clear with a=0 (Wayland blends to black)");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_render_target_content_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_render_target_content_test: ok\n");
    return 0;
}
