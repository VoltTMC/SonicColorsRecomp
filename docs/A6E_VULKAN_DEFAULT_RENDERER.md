# A6e — Vulkan Default Renderer

**Base:** `origin/main` @ A6d (`64c77d0`)  
**Scope:** Make Vulkan the default host GPU API on Linux and Windows. No GX/Vulkan subsystem rewrite. Does **not** claim A5q TR1 outdoor character/HUD visual sign-off.

## Selection paths (all default to Vulkan)

| Entry | Behaviour |
|---|---|
| Fresh `config.ini` | `renderer = vulkan` |
| Existing ini **without** `renderer=` | Runtime resolves to Vulkan (struct default); next save writes `renderer = vulkan` |
| Explicit `renderer = d3d11` | Preserved |
| Invalid `renderer=` | Resolves to Vulkan |
| `--renderer` | Highest precedence |
| `SCR_RENDERER=` | Overrides config; overridden by CLI |
| Launcher / F1 Settings → Renderer | Combo: **Vulkan (default)** / D3D11 (diagnostic) |

Code: `runtime/gx/gfx_backend.{h,cpp}`, `runtime/config.*`, `runtime/main.cpp`, `runtime/gx/renderer.cpp`, `runtime/ui/settings_ui.cpp`.

## Runtime

`Renderer_Init` initialises **only** the selected backend. Vulkan path: window → `Vk_Init` → `VkGx_Init`. Failure **FATAL** with stage + error; **no** silent D3D11 fallback.

## Tests

`scr_a6e_renderer_default_test` — defaults, parse, invalid, precedence, Apply/SetBackend.

## Related

- `docs/A6E_RENDERER_CONFIGURATION_MIGRATION.md`
- `docs/A6E_VULKAN_STARTUP_AND_FAILURE_HANDLING.md`
- Outstanding outdoor visuals: `docs/A5Q_*` (unsigned-off)
