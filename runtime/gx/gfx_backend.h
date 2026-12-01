#pragma once
// A7v — Vulkan is the only host graphics API. Legacy "d3d11" strings migrate to Vulkan.
#include <string>

enum class GfxBackendKind
{
    Vulkan = 1,
};

// Parse any string. Empty / unknown / legacy "d3d11" → Vulkan.
GfxBackendKind Gfx_ParseBackend(const char* s);

GfxBackendKind Gfx_DefaultBackend();

// Precedence retained for compatibility, but every resolved value is Vulkan.
GfxBackendKind Gfx_ResolveBackend(const char* cliOrNull, const char* envOrNull, const char* configOrNull);

GfxBackendKind Gfx_SelectedBackend();
void Gfx_SetBackend(GfxBackendKind k);
void Gfx_ApplyConfigAndEnv(const char* configRenderer);
void Gfx_ResetBackendForTest();

const char* Gfx_BackendName(GfxBackendKind k);

// True if the stored/config string was a legacy D3D11 selection (migrated to Vulkan).
bool Gfx_WasLegacyD3D11Name(const char* s);
