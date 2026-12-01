# A7v — Launcher Settings → Vulkan

| Setting | Sink |
|---|---|
| Resolution / window / fullscreen | `Video_SetWindowSize` / `Window_*` → drawable size → `Window_TakeResized` → `Vk_SyncSwapchainToWindow` (A7w; see `docs/A7W_WINDOW_AND_PRESENTATION.md`) |
| VSync | `Vk_SetPresentVsync` (live) |
| Widescreen / integer scale | `g_videoConfig` → `Present_ComputeLetterbox` |
| Anisotropy | `g_config.anisotropy` → `VkGx_ResetSamplers` |
| FPS overlay | `g_config.showFpsOverlay` → OverlayVk |
| Internal scale | restart-required; `VkGx_Init` `efbScale` |

`gpu_adapter` LUID (`luid:`) values are cleared on config load; optional Vulkan name substring / `SCR_VK_DEVICE` remains.
