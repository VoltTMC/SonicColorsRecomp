// A81: outdoor black rect = A5l bind-skip after EFB-copy mutates pipe/vp/scissor.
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

struct Efb
{
    static constexpr int W = 640;
    static constexpr int H = 480;
    std::vector<uint8_t> px;
    Efb() : px((size_t)W * H, 0) {}
    void FillRect(int x0, int y0, int w, int h, uint8_t v)
    {
        for (int y = y0; y < y0 + h; y++)
            for (int x = x0; x < x0 + w; x++)
                if (x >= 0 && x < W && y >= 0 && y < H)
                    px[(size_t)y * W + x] = v;
    }
    bool RegionAll(int x0, int y0, int w, int h, uint8_t v) const
    {
        for (int y = y0; y < y0 + h; y++)
            for (int x = x0; x < x0 + w; x++)
                if (px[(size_t)y * W + x] != v)
                    return false;
        return true;
    }
    bool RegionAnyNonZero(int x0, int y0, int w, int h) const
    {
        for (int y = y0; y < y0 + h; y++)
            for (int x = x0; x < x0 + w; x++)
                if (px[(size_t)y * W + x] != 0)
                    return true;
        return false;
    }
};

struct StickyGpu
{
    bool opt = true;
    bool invalidateAfterCopy = true;
    uint64_t stickyPipe = 0;
    int stickyScW = 0;
    uint64_t gpuPipe = 0;
    int gpuScW = 0;

    void GxDraw(uint64_t pipe, int scW, Efb& efb, int x, int y, int w, int h, uint8_t color)
    {
        const bool skipPipe = opt && stickyPipe == pipe;
        const bool skipSc = opt && stickyScW == scW;
        if (!skipPipe)
        {
            gpuPipe = pipe;
            stickyPipe = pipe;
        }
        if (!skipSc)
        {
            gpuScW = scW;
            stickyScW = scW;
        }
        // Draw only where scissor allows; wrong pipe writes black.
        if (gpuPipe != pipe || gpuScW < w)
        {
            // clipped / wrong pipe → leave EFB black in character region
            return;
        }
        efb.FillRect(x, y, w, h, color);
    }

    void EfbCopy(uint64_t copyPipe, int copyScW)
    {
        gpuPipe = copyPipe;
        gpuScW = copyScW;
        // Pre-A81: sticky trackers NOT updated.
        if (invalidateAfterCopy)
        {
            stickyPipe = 0;
            stickyScW = 0;
        }
    }
};

int main()
{
    constexpr int sx = 250, sy = 288, sw = 104, sh = 72;

    // Pre-A81: EFB copy leaves small scissor + copy pipe; sticky still full-frame.
    {
        StickyGpu g;
        g.invalidateAfterCopy = false;
        Efb efb;
        efb.FillRect(0, 0, 640, 480, 40);
        efb.FillRect(sx, sy, sw, sh, 0); // cleared character footprint
        g.GxDraw(0x51, 640, efb, 10, 10, 20, 20, 90);
        g.EfbCopy(0xC0, sw); // copy pass ~104 wide
        g.GxDraw(0x51, 640, efb, sx, sy, sw, sh, 200); // skip → wrong GPU state
        Expect(efb.RegionAll(sx, sy, sw, sh, 0), "pre-A81 black rect (missing Sonic)");
        Expect(efb.px[(size_t)10 * 640 + 10] == 90, "surround preserved");
    }

    // Fixed: invalidate after copy → Sonic pixels written.
    {
        StickyGpu g;
        g.invalidateAfterCopy = true;
        Efb efb;
        efb.FillRect(0, 0, 640, 480, 40);
        g.GxDraw(0x51, 640, efb, 10, 10, 20, 20, 90);
        g.EfbCopy(0xC0, sw);
        g.GxDraw(0x51, 640, efb, sx, sy, sw, sh, 200);
        Expect(efb.RegionAnyNonZero(sx, sy, sw, sh), "fixed Sonic pixels");
        Expect(!efb.RegionAll(sx, sy, sw, sh, 0), "fixed not solid black");
        // Repeated identical draw still benefits from sticky within pass.
        const uint64_t pipeBefore = g.stickyPipe;
        g.GxDraw(0x51, 640, efb, sx, sy, sw, sh, 200);
        Expect(g.stickyPipe == pipeBefore, "in-pass sticky retained");
    }

    // Unopt never skips.
    {
        StickyGpu g;
        g.opt = false;
        g.invalidateAfterCopy = false;
        Efb efb;
        g.GxDraw(0x51, 640, efb, sx, sy, sw, sh, 1);
        g.EfbCopy(0xC0, sw);
        g.GxDraw(0x51, 640, efb, sx, sy, sw, sh, 200);
        Expect(efb.RegionAll(sx, sy, sw, sh, 200), "unopt always rebinds");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_outdoor_black_rectangle_reproduction_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_outdoor_black_rectangle_reproduction_test: ok\n");
    return 0;
}
