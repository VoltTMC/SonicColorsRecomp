// A6e: Vulkan default, resolve precedence, config migration helpers.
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
    ExpectKind(Gfx_DefaultBackend(), GfxBackendKind::Vulkan, "default is vulkan");

    ExpectKind(Gfx_ParseBackend(""), GfxBackendKind::Vulkan, "empty → vulkan");
    ExpectKind(Gfx_ParseBackend(nullptr), GfxBackendKind::Vulkan, "null → vulkan");
    ExpectKind(Gfx_ParseBackend("vulkan"), GfxBackendKind::Vulkan, "vulkan");
    ExpectKind(Gfx_ParseBackend("VK"), GfxBackendKind::Vulkan, "VK");
    ExpectKind(Gfx_ParseBackend("d3d11"), GfxBackendKind::D3D11, "d3d11");
    ExpectKind(Gfx_ParseBackend("D3D"), GfxBackendKind::D3D11, "D3D");
    ExpectKind(Gfx_ParseBackend("not-a-backend"), GfxBackendKind::Vulkan, "invalid → vulkan");

    // Fresh / missing config
    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, nullptr), GfxBackendKind::Vulkan, "all missing → vulkan");
    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, ""), GfxBackendKind::Vulkan, "empty config → vulkan");

    // Explicit config
    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, "vulkan"), GfxBackendKind::Vulkan, "config vulkan");
    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, "d3d11"), GfxBackendKind::D3D11, "config d3d11 kept");
    ExpectKind(Gfx_ResolveBackend(nullptr, nullptr, "garbage"), GfxBackendKind::Vulkan, "invalid config → vulkan");

    // Env overrides config
    ExpectKind(Gfx_ResolveBackend(nullptr, "vulkan", "d3d11"), GfxBackendKind::Vulkan, "env > config");
    ExpectKind(Gfx_ResolveBackend(nullptr, "d3d11", "vulkan"), GfxBackendKind::D3D11, "env d3d11 > config");

    // CLI overrides env and config
    ExpectKind(Gfx_ResolveBackend("vulkan", "d3d11", "d3d11"), GfxBackendKind::Vulkan, "cli > env");
    ExpectKind(Gfx_ResolveBackend("d3d11", "vulkan", "vulkan"), GfxBackendKind::D3D11, "cli d3d11");

    // Process selection: config+env apply; CLI wins
    SetEnv("SCR_RENDERER", nullptr);
    Gfx_ResetBackendForTest();
    Gfx_ApplyConfigAndEnv(nullptr);
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::Vulkan, "Apply null config → vulkan");

    Gfx_ResetBackendForTest();
    Gfx_ApplyConfigAndEnv("d3d11");
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::D3D11, "Apply config d3d11");

    Gfx_ResetBackendForTest();
    SetEnv("SCR_RENDERER", "vulkan");
    Gfx_ApplyConfigAndEnv("d3d11");
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::Vulkan, "env beats config in Apply");
    SetEnv("SCR_RENDERER", nullptr);

    Gfx_ResetBackendForTest();
    Gfx_SetBackend(GfxBackendKind::D3D11);
    Gfx_ApplyConfigAndEnv("vulkan");
    ExpectKind(Gfx_SelectedBackend(), GfxBackendKind::D3D11, "CLI/SetBackend beats Apply");

    Gfx_ResetBackendForTest();
    Expect(std::strcmp(Gfx_BackendName(GfxBackendKind::Vulkan), "vulkan") == 0, "name vulkan");
    Expect(std::strcmp(Gfx_BackendName(GfxBackendKind::D3D11), "d3d11") == 0, "name d3d11");

    // Config text shape (migration: missing key stays default vulkan in Config struct)
    {
        // Simulate migration: old ini without renderer= → struct default "vulkan"
        std::string missingKeyDefault = "vulkan";
        ExpectKind(Gfx_ParseBackend(missingKeyDefault.c_str()), GfxBackendKind::Vulkan,
                   "legacy missing key → vulkan default string");
        std::string explicitOld = "d3d11";
        ExpectKind(Gfx_ParseBackend(explicitOld.c_str()), GfxBackendKind::D3D11, "explicit d3d11 persists");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a6e_renderer_default_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a6e_renderer_default_test: ok\n");
    return 0;
}
