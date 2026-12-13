#include "gfx_backend.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

static GfxBackendKind s_backend = GfxBackendKind::D3D11;
static bool s_set = false;

static bool VulkanAllowed()
{
    const char* e = std::getenv("SCR_ALLOW_VULKAN");
    return e && e[0] && e[0] != '0';
}

GfxBackendKind Gfx_DefaultBackend()
{
    return GfxBackendKind::D3D11;
}

GfxBackendKind Gfx_ParseBackend(const char* s)
{
    if (!s || !s[0]) return Gfx_DefaultBackend();
    char buf[32]{};
    size_t n = 0;
    for (; s[n] && n + 1 < sizeof(buf); n++)
        buf[n] = (char)std::tolower((unsigned char)s[n]);
    buf[n] = 0;
    if (std::strcmp(buf, "d3d11") == 0 || std::strcmp(buf, "d3d") == 0 || std::strcmp(buf, "dx11") == 0)
        return GfxBackendKind::D3D11;
    if (std::strcmp(buf, "vulkan") == 0 || std::strcmp(buf, "vk") == 0)
        return VulkanAllowed() ? GfxBackendKind::Vulkan : GfxBackendKind::D3D11;
    return Gfx_DefaultBackend();
}

GfxBackendKind Gfx_ResolveBackend(const char* cliOrNull, const char* envOrNull, const char* configOrNull)
{
    if (cliOrNull) return Gfx_ParseBackend(cliOrNull);
    if (envOrNull) return Gfx_ParseBackend(envOrNull);
    if (configOrNull && configOrNull[0]) return Gfx_ParseBackend(configOrNull);
    return Gfx_DefaultBackend();
}

void Gfx_SetBackend(GfxBackendKind k)
{
    if (k == GfxBackendKind::Vulkan && !VulkanAllowed())
        k = GfxBackendKind::D3D11;
    s_backend = k;
    s_set = true;
}

void Gfx_ApplyConfigAndEnv(const char* configRenderer)
{
    if (s_set) return;
    const char* env = std::getenv("SCR_RENDERER");
    s_backend = Gfx_ResolveBackend(nullptr, env, configRenderer);
    if (s_backend == GfxBackendKind::Vulkan && !VulkanAllowed())
        s_backend = GfxBackendKind::D3D11;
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
    return s_backend;
}

const char* Gfx_BackendName(GfxBackendKind k)
{
    switch (k)
    {
    case GfxBackendKind::Vulkan: return "vulkan";
    case GfxBackendKind::D3D11:
    default: return "d3d11";
    }
}
