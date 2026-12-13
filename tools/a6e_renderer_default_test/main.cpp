// A202: D3D11 product default; Vulkan only with SCR_ALLOW_VULKAN=1.
#include "../../runtime/gx/gfx_backend.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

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

#ifdef _WIN32
#include <stdlib.h>
static void SetEnv(const char* k, const char* v)
{
    if (!v) _putenv_s(k, "");
    else _putenv_s(k, v);
}
#else
static void SetEnv(const char* k, const char* v)
{
    if (!v || !v[0]) unsetenv(k);
    else setenv(k, v, 1);
}
#endif

int main()
{
    SetEnv("SCR_ALLOW_VULKAN", nullptr);

    ExpectKind(Gfx_DefaultBackend(), GfxBackendKind::D3D11, "default is d3d11");

    ExpectKind(Gfx_ParseBackend(""), GfxBackendKind::D3D11, "empty → d3d11");
    ExpectKind(Gfx_ParseBackend(nullptr), GfxBackendKind::D3D11, "null → d3d11");
    ExpectKind(Gfx_ParseBackend("d3d11"), GfxBackendKind::D3D11, "d3d11");
    ExpectKind(Gfx_ParseBackend("D3D"), GfxBackendKind::D3D11, "D3D");
    // Without SCR_ALLOW_VULKAN, vulkan coerces to D3D11.
    ExpectKind(Gfx_ParseBackend("vulkan"), GfxBackendKind::D3D11, "vulkan coerced");
    ExpectKind(Gfx_ParseBackend("not-a-backend"), GfxBackendKind::D3D11, "invalid → d3d11");

    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, nullptr), GfxBackendKind::D3D11, "all missing → d3d11");
    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, "d3d11"), GfxBackendKind::D3D11, "config d3d11");
    ExpectKind(Gfx_ResolveBackend(nullptr, "d3d11", "vulkan"), GfxBackendKind::D3D11, "env d3d11");

    SetEnv("SCR_ALLOW_VULKAN", "1");
    ExpectKind(Gfx_ParseBackend("vulkan"), GfxBackendKind::Vulkan, "vulkan allowed");
    ExpectKind(Gfx_ResolveBackend("vulkan", nullptr, nullptr), GfxBackendKind::Vulkan, "cli vulkan allowed");
    SetEnv("SCR_ALLOW_VULKAN", nullptr);

    SetEnv("SCR_RENDERER", nullptr);
    Gfx_ResetBackendForTest();
    Gfx_ApplyConfigAndEnv(nullptr);
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::D3D11, "Apply null → d3d11");

    Gfx_ResetBackendForTest();
    Gfx_SetBackend(GfxBackendKind::Vulkan);
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::D3D11, "SetBackend vulkan coerced");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::puts("a6e_renderer_default_test: ok");
    return 0;
}
