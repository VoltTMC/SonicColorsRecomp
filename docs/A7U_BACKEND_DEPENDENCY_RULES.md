# A7u — Backend Dependency Rules

## Forbidden in `runtime/render/vulkan/*.{h,cpp}` (direct includes)

- `gx_state.h`, `gx_fifo*`, `gx_shadow*`, `gx_defer*`
- `vertex_loader.h`, `gfx_draw.h`, `shadergen_glsl.h`
- Any use of identifier `g_gx` in code (not comments)

Enforced by `scr_a7u_vulkan_backend_boundary_test` (filesystem include + identifier scan).

## Forbidden in `vulkan_backend.h`

- GX staging (`gfx_draw.h`, `native_render.h`)
- Private GX protocol headers

## Allowed

- `runtime/render/native_*.h` (operations, frame, pipeline, targets, …)
- `vk_device.h` / Vulkan headers (backend-private)
- Transitional `.cpp` include of `gx/native_render.h` for `NativeDrawPacket` definition
- `gx/shadergen.h` for sealed key sizeof/memcmp only
- Shared present/config headers listed in A7U_GX_COMPATIBILITY_SEPARATION.md

## GX adapters

`runtime/gx/vk/` may include `gfx_draw.h` and call into the backend with native types only.
