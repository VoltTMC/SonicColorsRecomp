# A7v — D3D11 Retirement

Removed from the application:

- DXVK FetchContent and `vkd3d-shader` ExternalProject
- Windows `d3d11` / `dxgi` / `d3dcompiler` link libs
- `imgui_impl_dx11`; launcher uses `imgui_impl_sdlrenderer3`
- App compile of `dxbc_fixup.cpp` and Linux `d3dcompiler.cpp`
- D3D device/EFB/shader-worker bodies formerly in `renderer.cpp`
- D3D `Overlay_Init`; in-game overlay is `Overlay_InitVulkan` only

Historical notes in older docs that mention D3D11 as a selectable runtime are legacy.
