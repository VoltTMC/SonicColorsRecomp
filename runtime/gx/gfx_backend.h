#pragma once
// Host graphics API selection. GX translation stays shared; only the RHI changes.
#include <string>

enum class GfxBackendKind
{
    D3D11 = 0,   // retained for diagnostics / explicit opt-in (Linux: DXVK; Windows: native)
    Vulkan = 1,  // A6e default — primary renderer on Linux and Windows
};

// Parse "d3d11" / "vulkan" (case-insensitive). Empty or unknown → Gfx_DefaultBackend().
GfxBackendKind Gfx_ParseBackend(const char* s);

// A6e: Vulkan is the default for fresh installs and unspecified configs.
GfxBackendKind Gfx_DefaultBackend();

// Precedence (A6e): CLI > SCR_RENDERER env > config.ini renderer= > default.
// Null means "source not provided". Empty/invalid strings resolve to Vulkan (default),
// except a provided CLI/env/config value of "d3d11" (etc.) selects D3D11.
GfxBackendKind Gfx_ResolveBackend(const char* cliOrNull, const char* envOrNull, const char* configOrNull);

GfxBackendKind Gfx_SelectedBackend();
// Explicit selection (CLI --renderer). Wins over env/config until process exit / Reset.
void Gfx_SetBackend(GfxBackendKind k);
// Apply env + config when CLI did not call Gfx_SetBackend. Idempotent if already set.
void Gfx_ApplyConfigAndEnv(const char* configRenderer);
// Test helper: clear process selection state.
void Gfx_ResetBackendForTest();

const char* Gfx_BackendName(GfxBackendKind k);
