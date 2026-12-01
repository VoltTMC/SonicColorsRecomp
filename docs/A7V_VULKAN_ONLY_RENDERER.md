# A7v — Vulkan-Only Renderer

Vulkan is the only game renderer. `GfxBackendKind` has a single value (`Vulkan`). Legacy config/CLI/env names such as `d3d11` resolve to Vulkan via `Gfx_ParseBackend` / `Gfx_ResolveBackend` / `Gfx_WasLegacyD3D11Name`.

Game draw path: GX FIFO → `FlushVulkan` → `NativeRender_SubmitDraw` → `runtime/render/vulkan/`. There is no D3D11 flush body, HLSL compile path, or DXGI present in the app.
