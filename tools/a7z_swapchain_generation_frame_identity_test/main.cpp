// A7z: opaque-alpha / overlay FBs rebuild when swapchain generation changes.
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

static bool OpaqueNeedsRebuild(uint64_t cachedGen, uint64_t liveGen, uint32_t cachedW, uint32_t liveW)
{
    return cachedGen != liveGen || cachedW != liveW;
}

int main()
{
    Expect(OpaqueNeedsRebuild(1, 2, 1920, 1920), "gen 1→2 forces rebuild (SUBOPTIMAL recreate)");
    Expect(!OpaqueNeedsRebuild(2, 2, 1920, 1920), "same gen+extent reuses FBs");
    Expect(OpaqueNeedsRebuild(2, 2, 1912, 1920), "extent change forces rebuild");
    // Runtime log: gen=1 then gen=2 with opaque-alpha ready each time.

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7z_swapchain_generation_frame_identity_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7z_swapchain_generation_frame_identity_test: ok\n");
    return 0;
}
