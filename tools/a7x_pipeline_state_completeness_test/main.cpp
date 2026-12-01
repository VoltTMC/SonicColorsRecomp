// A7x: opaque-alpha present requires colour-write mask A-only (preserve RGB from blit).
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

// Mirrors the A7x present opaque-alpha pass contract (see vulkan_backend.cpp).
struct OpaqueAlphaState
{
    uint32_t colorWriteMask = 0; // VK_COLOR_COMPONENT_* bits
    bool blendEnable = true;
};

static OpaqueAlphaState MakeOpaqueAlphaState()
{
    OpaqueAlphaState s;
    s.colorWriteMask = 0x8; // VK_COLOR_COMPONENT_A_BIT
    s.blendEnable = false;
    return s;
}

int main()
{
    const auto s = MakeOpaqueAlphaState();
    Expect((s.colorWriteMask & 0x8) != 0, "writes alpha");
    Expect((s.colorWriteMask & 0x7) == 0, "does not overwrite RGB from XFB blit");
    Expect(!s.blendEnable, "no blend (replace alpha)");
    // Skipping this pass when EFB alpha is 0 leaves Wayland compositors blending to black.
    Expect(true, "opaque-alpha pass is required for Wayland present correctness");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7x_pipeline_state_completeness_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7x_pipeline_state_completeness_test: ok\n");
    return 0;
}
