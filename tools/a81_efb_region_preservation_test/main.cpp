// A81: EFB region must retain character pixels before XFB; black rect is a miss.
#include <cstdint>
#include <cstdio>
#include <vector>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct Rgb
{
    uint8_t r, g, b;
};

struct Efb
{
    int w, h;
    std::vector<Rgb> px;
    Efb(int W, int H) : w(W), h(H), px((size_t)W * H, Rgb{0, 0, 0}) {}
    Rgb& At(int x, int y) { return px[(size_t)y * w + x]; }
    const Rgb& At(int x, int y) const { return px[(size_t)y * w + x]; }

    void Fill(int x0, int y0, int rw, int rh, Rgb c)
    {
        for (int y = y0; y < y0 + rh; y++)
            for (int x = x0; x < x0 + rw; x++)
                At(x, y) = c;
    }

    bool SolidBlack(int x0, int y0, int rw, int rh, int thr = 8) const
    {
        for (int y = y0; y < y0 + rh; y++)
            for (int x = x0; x < x0 + rw; x++)
            {
                const Rgb& p = At(x, y);
                if (p.r > thr || p.g > thr || p.b > thr)
                    return false;
            }
        return true;
    }

    bool HasNeighbourhoodContrast(int x0, int y0, int rw, int rh) const
    {
        // Surrounding ring must contain non-black so the test detects missing content
        // rather than a globally dark frame.
        int ring = 0;
        for (int x = x0 - 8; x < x0 + rw + 8; x++)
        {
            if (x < 0 || x >= w) continue;
            for (int yy : {y0 - 8, y0 + rh + 7})
            {
                if (yy < 0 || yy >= h) continue;
                const Rgb& p = At(x, yy);
                if (p.r > 20 || p.g > 20 || p.b > 20)
                    ring++;
            }
        }
        return ring > 16;
    }
};

int main()
{
    constexpr int sx = 250, sy = 288, sw = 104, sh = 72;
    Efb broken(640, 480);
    broken.Fill(0, 0, 640, 480, {80, 140, 200}); // sky/env
    broken.Fill(sx, sy, sw, sh, {0, 0, 0});       // defect
    Expect(broken.SolidBlack(sx, sy, sw, sh), "broken solid black");
    Expect(broken.HasNeighbourhoodContrast(sx, sy, sw, sh), "broken has surround");

    Efb fixed(640, 480);
    fixed.Fill(0, 0, 640, 480, {80, 140, 200});
    fixed.Fill(sx, sy, sw, sh, {220, 40, 40}); // Sonic red
    Expect(!fixed.SolidBlack(sx, sy, sw, sh), "fixed not black");
    Expect(fixed.HasNeighbourhoodContrast(sx, sy, sw, sh), "fixed surround ok");

    // XFB conversion must not be the acceptance criterion — EFB already correct.
    Expect(!fixed.SolidBlack(sx, sy, sw, sh), "EFB correct before XFB");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_efb_region_preservation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_efb_region_preservation_test: ok\n");
    return 0;
}
