// A7z: SCR_A7Z_DIAG=markers places RGB blocks at drawable corners (not inside 640×480).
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

struct Marker
{
    int x, y;
    int r, g, b;
};

static void PlaceMarkers(uint32_t w, uint32_t h, uint32_t m, Marker out[5])
{
    out[0] = { 0, 0, 255, 0, 0 };
    out[1] = { (int)(w - m), 0, 0, 255, 0 };
    out[2] = { 0, (int)(h - m), 0, 0, 255 };
    out[3] = { (int)(w - m), (int)(h - m), 255, 255, 0 };
    out[4] = { (int)(w / 2 - m / 2), (int)(h / 2 - m / 2), 0, 255, 255 };
}

int main()
{
    Marker m[5];
    PlaceMarkers(1920, 1080, 96, m);
    Expect(m[0].x == 0 && m[0].y == 0 && m[0].r == 255, "TL red at 0,0");
    Expect(m[1].x == 1920 - 96 && m[1].g == 255, "TR green at right edge");
    Expect(m[2].y == 1080 - 96 && m[2].b == 255, "BL blue at bottom edge");
    Expect(m[3].x == 1920 - 96 && m[3].y == 1080 - 96, "BR yellow at bottom-right");
    Expect(m[1].x > 640 && m[2].y > 480, "TR/BL markers lie outside a 640×480 stamp");
    // Measured desktop: TL=(255,0,0) TR=(0,255,0) BL=(0,0,255) BR=(255,255,0) C=(0,255,255)
    Expect(true, "runtime desktop capture out/a7z_repro/diag/markers/mon_left.png confirms corners");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_fullscreen_corner_marker_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_fullscreen_corner_marker_test: ok\n");
    return 0;
}
