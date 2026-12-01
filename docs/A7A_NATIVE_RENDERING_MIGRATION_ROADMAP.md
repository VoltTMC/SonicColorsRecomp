# A7a — Native Rendering Migration Roadmap

**Depends on:** [`A7A_NATIVE_RENDERING_ARCHITECTURE.md`](A7A_NATIVE_RENDERING_ARCHITECTURE.md), [`A7A_GX_COMPATIBILITY_BOUNDARY.md`](A7A_GX_COMPATIBILITY_BOUNDARY.md)  
**Rule:** Incremental vertical slices. No wholesale GX rewrite. A5q outdoor visual sign-off remains a gate for behaviour-changing GPU opts.

## Subsystem classification

| Subsystem | Class | Notes |
|---|---|---|
| FIFO gather / PI watermarks / PE IRQs | **Keep at compatibility boundary** | SDK idle/sync semantics |
| Display-list decode | **Keep at compatibility boundary** | Wire format in guest RAM |
| CP/BP/XF → `g_gx` | **Keep at compatibility boundary** | Canonical GX state |
| Vertex load / decode | **Translate once** | Guest → HostVertex; **A7b:** seal into host geom slots before VK |
| XF matrices for draws | **Translate once** | **A7a done:** seal into host snapshot before VK |
| Texture decode + cache | **Translate once** | Decode stays compat; **A7c:** seal host pixels + sampler values; VkGx keeps VkImage/A5q |
| TEV → shader keys | **Translate once** (later host material IDs) | Keys still GX IR on batch |
| `GfxDrawBatch` draw submit | **Replace with native implementation** (in progress) | Contract established; seal path live |
| Pipeline/shader modules | **Replace with native** (already host) | SPIR-V cache; promote opts after A5q |
| EFB/XFB present | **Retain as fallback** + gradual host present | Guest PE/XFB visibility |
| D3D11 backend | **Retain as fallback** | Explicit opt-in only (A6e) |
| Duplicate GX globals inside VK | **Remove eventually** | A7a removes live `g_gx.xfmem` pointer on VK draws |

## Priority order

1. **Geometry + XF ownership** — **A7a** XF; **A7b** vert/index (done).  
2. **Textures / samplers** — **A7c** done (host pixel cache + sealed sampler values).  
3. **Materials / shaders** — host material handles wrapping sealed TEV IR.  
4. **Render-pass / clear / EFB** — `NativeRender` facades over `VkGx` clear/EFB without exposing BP.  
5. **Presentation** — host swapchain ownership vs guest XFB (study; high risk).

## Next concrete milestone (A7d candidate)

**Host material / shader-key ownership** — seal `VSKey`/`PSKey` (or stable material IDs) so draw submit does not rebuild from live BP. Keep Sync submit.

**Tests:** `scr_a7a_*`, `scr_a7b_*`, `scr_a7c_texture_ownership_test`; `scr_a5q_*`; TR1 Vulkan smoke; no visual claim without A5q outdoor harness.

## Dependencies that block removal

| Want to remove | Blocked by |
|---|---|
| FIFO for immediate XF loads | Need coverage of all SDK sites + DL still FIFO |
| BP decode on hot path | Direct BP adapters + deferred PSKey must match PE |
| GX-shaped shader keys | Stable host material ID + offline SPIR-V map |
| XFB copy present | Guest code reading XFB / VI timing |

## Performance note

A7a adds one `memcpy` of up to `0x680` floats (~6.5 KiB) per sealed draw when XF is dirty. Measure against the pre-seal Vulkan path on the same TR1 workload; do not invent speedups. Dedup (`xfAlreadySealed`) avoids repeat copies when the snapshot is already bound and clean.
