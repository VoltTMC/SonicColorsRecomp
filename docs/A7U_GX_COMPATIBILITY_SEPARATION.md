# A7u — GX Compatibility Separation

```
Recompiled game → GX compatibility (runtime/gx) → NativeRender → Native Vulkan backend → driver
```

| Layer | Owns |
|---|---|
| GX compatibility | FIFO/DL, BP/CP/XF, VCD/VAT, texture/TLUT decode, prim expand, seal into native packets/ops, VI timing |
| NativeRender (`runtime/render` + `gx/native_render.*`) | Host-native IR, packets, frames, targets, lifetime tables |
| Vulkan backend (`runtime/render/vulkan`) | Vk objects, recording, submit, caches, retirement |

## Before → after

**Before:** Vulkan execution lived under `runtime/gx/vk/` and `vk_gx.h` included `gfx_draw.h`. EFB copies took `GfxEfbCopyRequest`; `VkGx_Draw(GfxDrawBatch)` lived in the same TU as GPU execution.

**After:** Execution TU is `runtime/render/vulkan/vulkan_backend.cpp`. EFB copies take `NativeEfbCopyRequest`. `GfxDrawBatch` / legacy `GfxEfbCopyRequest` adapters live only in `runtime/gx/vk/vk_gx_compat.cpp`.

## Remaining shared surfaces (intentional)

- Sealed `VSKey`/`PSKey` on `NativeDrawPacket` (host identity; not live `g_gx`)
- `NativeDrawPacket` still declared in `gx/native_render.h` (pulls GX-shaped staging types for tex binds) — backend consumes the sealed packet, does not decode GX
- `present_layout.h`, `config.h`, `video.h` for launcher present/aniso
- `gfx_native.h` for optional present profiling hooks
