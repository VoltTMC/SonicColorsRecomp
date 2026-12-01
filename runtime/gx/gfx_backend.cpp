#include "gfx_backend.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

static GfxBackendKind s_backend = GfxBackendKind::Vulkan;
static bool s_set = false;

GfxBackendKind Gfx_DefaultBackend()
{
    return GfxBackendKind::Vulkan;
}

bool Gfx_WasLegacyD3D11Name(const char* s)
{
    if (!s || !s[0]) return false;
    char buf[32]{};
    size_t n = 0;
    for (; s[n] && n + 1 < sizeof(buf); n++)
        buf[n] = (char)std::tolower((unsigned char)s[n]);
    buf[n] = 0;
    return std::strcmp(buf, "d3d11") == 0 || std::strcmp(buf, "d3d") == 0 ||
           std::strcmp(buf, "dx11") == 0 || std::strcmp(buf, "dxgi") == 0;
}

GfxBackendKind Gfx_ParseBackend(const char* /*s*/)
{
    // A7v: every name resolves to Vulkan (including legacy d3d11).
    return GfxBackendKind::Vulkan;
}

GfxBackendKind Gfx_ResolveBackend(const char* /*cliOrNull*/, const char* /*envOrNull*/,
                                  const char* /*configOrNull*/)
{
    return Gfx_DefaultBackend();
}

void Gfx_SetBackend(GfxBackendKind k)
{
    (void)k;
    s_backend = GfxBackendKind::Vulkan;
    s_set = true;
}

void Gfx_ApplyConfigAndEnv(const char* /*configRenderer*/)
{
    if (s_set) return;
    s_backend = GfxBackendKind::Vulkan;
    s_set = true;
}

void Gfx_ResetBackendForTest()
{
    s_backend = Gfx_DefaultBackend();
    s_set = false;
}

GfxBackendKind Gfx_SelectedBackend()
{
    if (!s_set)
        Gfx_ApplyConfigAndEnv(nullptr);
    return GfxBackendKind::Vulkan;
}

const char* Gfx_BackendName(GfxBackendKind /*k*/)
{
    return "vulkan";
}
