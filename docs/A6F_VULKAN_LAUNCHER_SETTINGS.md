# A6f — Vulkan Launcher Settings

**Base:** `origin/main` @ A6e (`5016347`)  
**Root cause:** `Renderer_Init` Vulkan path returned before `Video_Init` / `Overlay_Init`, and `VkGx_PresentXfb` / Vulkan samplers never read `g_config` / `g_videoConfig` the way D3D11 did.

## Lifecycle

Launcher / F1 UI → `g_config` / `Config_Save` → `g_videoConfig` (main) + `ApplyLive` → Vulkan device / swapchain / samplers / ImGui overlay.

## Settings support table

| Setting | Path | Vulkan status |
|---|---|---|
| Renderer | `config.renderer` / `Gfx_*` | Supported (A6e) |
| Window size | `Window_Create` / `Video_SetWindowSize` → surface caps → swapchain | **Fixed** — extent from window; recreate on resize |
| Fullscreen / exclusive | `Window_SetFullscreen` | Supported (platform; ApplyLive) |
| VSync | `VkInitOptions.vsync` / `Vk_SetPresentVsync` | **Fixed** — init + live recreate |
| Widescreen / integer scale | `Present_ComputeLetterbox` in `VkGx_PresentXfb` | **Fixed** — shared with D3D11 |
| Internal resolution | `VkGxInitOptions.efbScale` | Supported (restart) |
| Anisotropic filtering | `GetOrCreateSampler` + `samplerAnisotropy` device feature | **Fixed** — live via `VkGx_ResetSamplers` |
| FPS overlay | ImGui → `OverlayVk_Record` on present CB | **Fixed** |
| Settings overlay (F1) | same ImGui Vulkan path | **Fixed** |
| Input hints / toasts | same | **Fixed** |
| Show FPS / ui_scale | `g_config` in `Overlay_BuildFrame` | **Fixed** |
| Frame rate / host FPS cap | guest / `Perf_*` (renderer-independent) | Supported |
| GPU thread | HLE scheduling | Supported |
| Async shaders | D3D11 compile workers | **N/A** — Vulkan SPIR-V path differs; flag retained |
| HD texture packs | `HiRes_Find` is D3D11 SRV | **Unsupported** — scan still runs; decode/bind D3D-only |
| Graphics device (LUID) | DXGI adapter | **N/A** — Vulkan uses `SCR_VK_DEVICE` or non-`luid:` `gpu_adapter` as name substring |
| Audio / input / language / backups / hotkeys | non-GX | Supported (unchanged) |
| Mods / music / movie | non-GX | Supported |

## Key files

- `runtime/gx/present_layout.h` — shared letterbox
- `runtime/gx/vk/vk_device.*` — anisotropy feature, `Vk_SetPresentVsync`, recreate hook
- `runtime/gx/vk/vk_gx.*` — letterbox present, AF samplers, overlay record
- `runtime/ui/overlay*.cpp` / `overlay_vk.*` — ImGui Vulkan backend
- `tools/a6f_launcher_settings_test/` — letterbox + AF gate unit tests

## Outstanding (not A6f)

A5q TR1 outdoor character/HUD visual correctness remains unsigned-off.
