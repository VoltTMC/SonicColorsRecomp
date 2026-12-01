# A7a — Native Rendering Migration Roadmap

**Depends on:** [`A7A_NATIVE_RENDERING_ARCHITECTURE.md`](A7A_NATIVE_RENDERING_ARCHITECTURE.md), [`A7A_GX_COMPATIBILITY_BOUNDARY.md`](A7A_GX_COMPATIBILITY_BOUNDARY.md)  
**Rule:** Incremental vertical slices. No wholesale GX rewrite. A5q outdoor visual sign-off remains a gate for behaviour-changing GPU opts.

## Subsystem classification

| Subsystem | Class | Notes |
|---|---|---|
| FIFO gather / PI watermarks / PE IRQs | **Keep at compatibility boundary** | SDK idle/sync semantics |
| Display-list decode | **Keep at compatibility boundary** | Wire format in guest RAM |
| CP/BP/XF → `g_gx` | **Keep at compatibility boundary** | Canonical GX state |
| Vertex load / decode | **Translate once** | **A7i:** GX → packed `NativeVertex` into A7b (VK); D3D keeps HostVertex; A7h pack = oracle |
| Index / prim topology | **Translate once** | **A7j:** GX prim → list topo + U32 indices; `NativeDraw::Command` sealed for VK |
| Graphics pipeline state | **Translate once** | **A7k:** `NativePipeline::Description`; Vulkan `GetOrCreatePipe` consumes it (no live GX BP) |
| Complete draw submit | **Replace with native** | **A7l:** `NativeDrawPacket` + `VkGx_DrawPacket` (no GfxDrawBatch as VK authority) |
| EFB-copy cache freshness | **Translate once** | **A7m:** boundary fingerprint + `NativeEfbCopyLookup`; VK never hashes guest RAM |
| XF matrices for draws | **Translate once** | **A7a done:** seal into host snapshot before VK |
| Texture decode + cache | **Translate once** | **A7n:** `NativeTexture::Upload` + decode into A7c host cache at boundary; **A7c** samplers; VkGx uploads RGBA8 only (A5q) |
| TEV → shader keys | **Translate once** | **A7d** keys + **A7f** IR + **A7o** `NativeShader::Parameters` / Gpu UBO layout |
| Shader resource bind | **Translate once** | **A7p:** `NativeResource::Layout`/`Bindings`; VK DSL + sticky from sealed packet |
| GPU resource lifetime | **Formalise** | **A7q:** packet `RetainTable` + A5q fence retire; invalidation ≠ destroy |
| Frame execution boundary | **Formalise** | **A7r:** ordered `FrameCommand` stream; VK `ExecuteFrameCommand` (Sync) |
| Render targets / attachments | **Translate once** | **A7s/A7t:** `NativeRenderTarget::Target` + exact AttachmentRefs; VK `ResolveSealedTargetAttachments` (no primary singleton) |
| Vulkan backend organisation | **Separate** | **A7u:** `runtime/render/vulkan/` executes sealed native requests; GX adapters in `runtime/gx/vk/` |
| `GfxDrawBatch` draw submit | **Replace with native implementation** (in progress) | Contract established; seal path live |
| Pipeline/shader modules | **Replace with native** (already host) | A5o/A5p + A7k native pipe key; SPIR-V cache; promote opts after A5q |
| EFB/XFB present | **Translate once** (A7e facades) | Guest PE/VI orchestration retained; VK gets sealed host requests |
| D3D11 backend | **Retain as fallback** | Explicit opt-in only (A6e) |
| Duplicate GX globals inside VK | **Remove eventually** | A7a removes live `g_gx.xfmem` pointer on VK draws |

## Priority order

1. **Geometry + XF ownership** — **A7a** / **A7b** done; **A7g**–**A7j** layout/pack/direct verts + native draw/index.  
2. **Textures / samplers** — **A7c** ownership + **A7n** native upload / boundary decode.  
3. **Materials / shaders / pipelines / packet** — **A7d** keys + **A7f** IR + **A7k** pipe + **A7l** `NativeDrawPacket`.  
4. **Render-pass / clear / EFB / XFB** — **A7e** done; **A7m** EFB freshness.  
5. **Presentation depth** — further host swapchain ownership vs guest XFB (study; high risk; VI pacing stays guest).

## Next concrete milestone (post-A7u)

IR-keyed module cache / D3D HLSL migration; deeper host present — after A5q outdoor visual sign-off. Keep Sync submit; no render-graph rewrite.

**Tests:** `scr_a7a`–`scr_a7u_*`; `scr_a5q_*`; TR1 Vulkan smoke; no visual claim without A5q outdoor harness.

## Dependencies that block removal

| Want to remove | Blocked by |
|---|---|
| FIFO for immediate XF loads | Need coverage of all SDK sites + DL still FIFO |
| BP decode on hot path | Direct BP adapters + deferred PSKey must match PE |
| GX-shaped shader keys | Stable host material ID + offline SPIR-V map |
| XFB copy present | Guest code reading XFB / VI timing |

## Performance note

A7a adds one `memcpy` of up to `0x680` floats (~6.5 KiB) per sealed draw when XF is dirty. Measure against the pre-seal Vulkan path on the same TR1 workload; do not invent speedups. Dedup (`xfAlreadySealed`) avoids repeat copies when the snapshot is already bound and clean.

## A7v

Vulkan is the sole host GPU backend; D3D11 paths are retired. See `docs/A7V_VULKAN_ONLY_RENDERER.md`.
