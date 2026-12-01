# A7v — Launcher Settings → Vulkan

| Setting | Sink |
|---|---|
| Resolution / window / fullscreen | `Video_SetWindowSize` / `Window_*` → drawable size → swapchain recreate |
| VSync | `Vk_SetPresentVsync` (live) |
| Widescreen / integer scale | `g_videoConfig` → `Present_ComputeLetterbox` |
| Anisotropy | `g_config.anisotropy` → `VkGx_ResetSamplers` |
| FPS overlay | `g_config.showFpsOverlay` → OverlayVk |
| Internal scale | restart-required; `VkGx_Init` `efbScale` |

`gpu_adapter` LUID (`luid:`) values are cleared on config load; optional Vulkan name substring / `SCR_VK_DEVICE` remains.
