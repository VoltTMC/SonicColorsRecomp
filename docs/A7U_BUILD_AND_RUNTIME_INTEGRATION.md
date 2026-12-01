# A7u — Build and Runtime Integration

## Build

`file(GLOB_RECURSE RUNTIME_SOURCES runtime/*.cpp)` picks up `runtime/render/vulkan/*.cpp` and `runtime/gx/vk/vk_gx_compat.cpp` automatically. Shims:

- `runtime/gx/vk/vk_device.h` → `render/vulkan/vk_device.h`
- `runtime/gx/vk/vk_gx.h` → backend + GX adapters

Linux: `cmake --preset linux-clang && cmake --build --preset linux-clang`  
MinGW: `cmake --preset windows-mingw && cmake --build --preset windows-mingw`

## Launcher

Renderer selection, anisotropy (`VkGx_ResetSamplers`), widescreen/integer scale letterbox, overlay, and validation flags continue to flow through existing GX renderer init → `Vk_Init` / `VkGx_Init`. No new env opt-ins.

## D3D11

Legacy path unchanged under `runtime/gx/` (no HLSL migration in A7u).

## Tests

`scr_a7u_vulkan_backend_boundary_test` (+ A7a–A7t regression). Wine: run `out-windows/scr_a7u_vulkan_backend_boundary_test.exe`.
