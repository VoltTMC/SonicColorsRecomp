#pragma once
// Host graphics API selection. A202: D3D11 is the only product renderer (DX11 perf).
#include <string>

enum class GfxBackendKind
{
    D3D11 = 0, // product default — Linux: DXVK; Windows: native D3D11
    Vulkan = 1 // retained in tree for diagnostics; not selectable in product builds
};

// Parse "d3d11" / "vulkan". Empty/unknown → Gfx_DefaultBackend() (D3D11).
// "vulkan" is accepted only when SCR_ALLOW_VULKAN=1; otherwise coerced to D3D11.
GfxBackendKind Gfx_ParseBackend(const char* s);

GfxBackendKind Gfx_DefaultBackend();

// Precedence: CLI > SCR_RENDERER env > config.ini renderer= > default.
GfxBackendKind Gfx_ResolveBackend(const char* cliOrNull, const char* envOrNull, const char* configOrNull);

GfxBackendKind Gfx_SelectedBackend();
void Gfx_SetBackend(GfxBackendKind k);
void Gfx_ApplyConfigAndEnv(const char* configRenderer);
void Gfx_ResetBackendForTest();

const char* Gfx_BackendName(GfxBackendKind k);
