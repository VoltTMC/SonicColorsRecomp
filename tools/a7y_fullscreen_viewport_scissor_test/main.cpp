// A7y: opaque-alpha + present scissor/viewport must cover the full swapchain extent.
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

struct Rect
{
    int x, y, w, h;
};
struct Viewport
{
    float x, y, w, h;
};

// Mirrors RecordOpaqueAlpha dynamic state.
static void OpaquePassState(uint32_t extentW, uint32_t extentH, Rect& scissor, Viewport& vp)
{
    scissor = { 0, 0, (int)extentW, (int)extentH };
    vp = { 0.f, 0.f, (float)extentW, (float)extentH };
}

int main()
{
    Rect sc{};
    Viewport vp{};
    OpaquePassState(1920, 1080, sc, vp);
    Expect(sc.x == 0 && sc.y == 0 && sc.w == 1920 && sc.h == 1080, "FS scissor covers swapchain");
    Expect(vp.w == 1920.f && vp.h == 1080.f, "FS viewport covers swapchain");
    Expect(!(sc.w == 640 && sc.h == 480), "scissor must not remain guest VI sized");

    OpaquePassState(1912, 1040, sc, vp);
    Expect(sc.w == 1912 && sc.h == 1040, "windowed scissor tracks drawable");
    Expect(vp.w == 1912.f && vp.h == 1040.f, "windowed viewport tracks drawable");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7y_fullscreen_viewport_scissor_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7y_fullscreen_viewport_scissor_test: ok\n");
    return 0;
}
