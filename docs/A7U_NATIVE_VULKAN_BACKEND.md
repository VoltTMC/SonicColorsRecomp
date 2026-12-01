# A7u — Native Vulkan Backend

## Location

`runtime/render/vulkan/` owns the host Vulkan implementation:

| Module | Role |
|---|---|
| `vulkan_backend.h` / `.cpp` | Sealed native draw / frame / clear / EFB / XFB execution |
| `vk_device.*` | Instance, device, surface, swapchain |
| `vk_spv_*` | GLSL→SPIR-V compile + embedded blit modules |
| `shaders/` | Fixed blit SPIR-V assets |

## Public contract

Inputs are sealed host-native types only:

- `NativeDrawPacket`
- `NativeRender::FrameCommand` / `Frame`
- `NativeClearRequest` / `NativeEfbCopyRequest` / `NativeXfbPresentRequest` (`native_operations.h`)
- `NativeEfbCopyLookup`
- Attachment resolution via A7t `AttachmentRef` + host lookup

`Vk*` handles stay private to the backend. `vulkan_backend.h` does **not** include `gfx_draw.h`, `gx_state.h`, or FIFO/BP/CP headers.

## Compatibility facade

`runtime/gx/vk/vk_gx.h` + `vk_gx_compat.cpp` adapt GX staging types (`GfxDrawBatch`, `GfxEfbCopyRequest`) into native requests. New native/render code should include `render/vulkan/vulkan_backend.h` directly.

## Unchanged

Sync `Record → Execute`, single-EFB behaviour, XFB present path, A5q retirement, A5o/A5p caches, launcher anisotropy / letterbox via `g_config` / `g_videoConfig`.
