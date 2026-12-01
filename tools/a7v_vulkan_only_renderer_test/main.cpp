// A7v: Vulkan is the only host backend; legacy d3d11 names migrate.
#include "../../runtime/gx/gfx_backend.h"

#include <cstdio>
#include <cstring>

static int g_fails = 0;

static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static void ExpectKind(GfxBackendKind got, GfxBackendKind want, const char* msg)
{
    if (got != want)
    {
        std::fprintf(stderr, "FAIL: %s (got %s want %s)\n", msg, Gfx_BackendName(got), Gfx_BackendName(want));
        ++g_fails;
    }
}

int main()
{
    ExpectKind(Gfx_DefaultBackend(), GfxBackendKind::Vulkan, "default is vulkan");
    ExpectKind(Gfx_ParseBackend(""), GfxBackendKind::Vulkan, "empty → vulkan");
    ExpectKind(Gfx_ParseBackend(nullptr), GfxBackendKind::Vulkan, "null → vulkan");
    ExpectKind(Gfx_ParseBackend("vulkan"), GfxBackendKind::Vulkan, "vulkan");
    ExpectKind(Gfx_ParseBackend("d3d11"), GfxBackendKind::Vulkan, "d3d11 → vulkan");
    ExpectKind(Gfx_ParseBackend("D3D"), GfxBackendKind::Vulkan, "D3D → vulkan");
    ExpectKind(Gfx_ParseBackend("not-a-backend"), GfxBackendKind::Vulkan, "invalid → vulkan");

    Expect(Gfx_WasLegacyD3D11Name("d3d11"), "legacy d3d11 detected");
    Expect(Gfx_WasLegacyD3D11Name("DXGI"), "legacy dxgi detected");
    Expect(!Gfx_WasLegacyD3D11Name("vulkan"), "vulkan not legacy");

    ExpectKind(Gfx_ResolveBackend("d3d11", "d3d11", "d3d11"), GfxBackendKind::Vulkan, "resolve always vulkan");
    ExpectKind(Gfx_ResolveBackend(nullptr, "SCR_RENDERER=d3d11", "d3d11"), GfxBackendKind::Vulkan,
               "env/config d3d11 → vulkan");

    Gfx_ResetBackendForTest();
    Gfx_ApplyConfigAndEnv("d3d11");
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::Vulkan, "Apply d3d11 → vulkan");

    Gfx_ResetBackendForTest();
    Gfx_SetBackend(GfxBackendKind::Vulkan);
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::Vulkan, "SetBackend vulkan");

    Expect(std::strcmp(Gfx_BackendName(GfxBackendKind::Vulkan), "vulkan") == 0, "name vulkan");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7v_vulkan_only_renderer_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7v_vulkan_only_renderer_test: ok\n");
    return 0;
}
