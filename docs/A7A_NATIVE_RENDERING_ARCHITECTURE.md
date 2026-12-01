# A7a — Native Rendering Architecture

**Date:** 2026-12-01  
**Baseline tip:** `182d2cb` (A6f)  
**Scope:** Trace GX→Vulkan, formalise the host draw contract, seal XF ownership on the Vulkan hot path. Not a wholesale renderer rewrite.

## 1. Pipeline (source-backed)

```
Recompiled DOL / GX SDK (CPU fiber)
  → GXFIFO MMIO (0xCC008000) → GPFifo_Write*          [runtime/hw/mmio.cpp, gx/gx_fifo.cpp]
  → Gather pipe / SPSC ring / display-list RAM
  → RunCommands: CP / XF / BP / prim                   [gx_fifo.cpp → g_gx]
  → Render_Draw → DecodePacked (VK) + ExpandGxPrimitive [vertex_loader.*, native_draw.*]
  → FlushVulkan → GfxDrawBatch                         [gfx_draw.h]
  → NativeRender_SealDrawBatch / SubmitDraw            [native_render.*]  ← A7a–A7d + A7f–A7l
  → NativeShader_FromGxKeys / Intern                   [render/native_shader_ir.*] ← A7f
  → NativeVertex + NativeDraw::Command                 [native_vertex_layout.*, native_draw.*]
  → NativePipeline::Description                        [render/native_pipeline.*] ← A7k
  → NativeDrawPacket                                   [native_render.*] ← A7l
  → VkGx_DrawPacket → IR GLSL / packed VI / sealed pipe [vk/vk_gx.cpp]
  → EFB lookup: NativeEfbCopyLookup (boundary fp)      [A7m; no PhysPtr in VK]
  → Tex: NativeTexture::Upload (boundary decode→host)  [A7n; no GX decode in VK]
  → Params: NativeShader::Parameters → Gpu*Ubo         [A7o; no VSConstants in VK]
  → Res: NativeResource::Layout + Bindings             [A7p; sealed CIS/UBO reqs]
  → Life: NativeLifetime::RetainTable + A5q retire       [A7q; CPU retains / GPU fences]
  → Frame: NativeRender::FrameCommand stream           [A7r; ordered Record→Execute]
  → Target: NativeRenderTarget::Target                 [native_render_target.*] ← A7s/A7t
  → NativeRender_Clear / CopyEfb / PresentXfb          [native_render.*]  ← A7e
  → VkGx_ClearEfb / CopyEfbToTexture / PresentXfb      [vk/vk_gx.cpp]
```

D3D11 still uses `Flush()` → direct D3D binds (not the A7a seal path). Vulkan is the primary runtime backend (A6e).

## 2. Boundary classification (what Vulkan consumes)

| Input | Ownership at `VkGx_Draw` | Class |
|---|---|---|
| `batch.verts` / `indices` | **A7b:** NativeRender ping-pong snapshots; VK copies into rings during Sync submit | Host-owned |
| `batch.tex[]` | **A7c/A7n:** host pixels + `nativeUpload` (`NativeTexture::Upload`); sealed samplers; EFB/identity-only without rgba | Host-owned |
| `batch.vsKey` / `psKey` / blend·depth | **A7d:** shared shader identity + raster snapshots | Host-owned |
| `batch.shaderParams` | **A7o:** `NativeShader::Parameters` (Vulkan UBO source) | Host-owned |
| `packet.resourceLayout` / `resourceBindings` | **A7p:** shader resource requirements + sealed image/sampler identities | Host-owned |
| `packet.resourceRetains` | **A7q:** explicit retain identities + generations for sealed refs | Host-owned |
| `NativeRender::Frame` / `FrameCommand` | **A7r:** ordered Draw/Clear/EFB/XFB stream (Sync execute) | Host-owned |
| `packet.renderTarget` / clear·efb targets | **A7s/A7t:** sealed colour/depth AttachmentRefs; VK resolves exact id+gen (no primary singleton) | Host-owned |
| `batch.nativeShader` | **A7f:** typed `NativeShader::Program` for Vulkan GLSL | Host-owned |
| `batch.nativeVertexLayout` | **A7g:** typed `NativeVertex::Layout` for Vulkan VI | Host-owned |
| `batch.nativeDraw` | **A7j:** sealed list topology + index range | Host-owned |
| `batch.nativePipeline` | **A7k:** sealed `NativePipeline::Description` (VkPipeKey) | Host-owned |
| `NativeDrawPacket` | **A7l:** complete sealed aggregate submitted to Vulkan | Host-owned |
| `batch.xfmem` | **A7a:** host snapshot in `NativeRender` (never `g_gx.xfmem`) | Host-owned |
| `vs` / `ps` / `vsKey` / `psKey` | Value members of batch | Host-owned (keys still GX-shaped IR) |
| viewport / scissor | A7d snapshots; **dynamic** VK state (not in pipe key) | Host-owned |
| cull / topo / blend / depth | Sealed into `nativePipeline` (A7k); scalars remain on batch | Host-owned |
| GX FIFO bytes | Not visible to Vulkan | Compatibility front-end only |
| PPC `GX*` structs | Not inspected by Vulkan | Compatibility / optional direct adapters |
| Mutable `g_gx` during draw | **Must not** be read by `VkGx_Draw` (verified: no `g_gx` refs in `vk_gx.cpp`) | Shared guest/host state stays above the seal |

## 3. Existing contract: `GfxDrawBatch`

`GfxDrawBatch` already is the backend-independent draw object. A7a **extends ownership rules** rather than inventing a competing command list:

- Formal contract header: `runtime/gx/native_render.h`
- Seal + submit: `NativeRender_SealDrawBatch` / `NativeRender_SubmitDraw`
- FlushVulkan calls `NativeRender_SubmitDraw` instead of raw `VkGx_Draw`

TEV keys remain GX IR (“translate once” later). **A7e:** clears / EFB copies / XFB present enter Vulkan via `NativeRender_Clear` / `CopyEfb` / `PresentXfb` with sealed host requests (no live BP / guest VA at the VkGx surface for those ops).

## 4. Most expensive / restrictive dependencies

1. **FIFO + DL decode** — display lists encode GX wire format in guest RAM; keep at compatibility boundary.  
2. **TEV → shader keys** — dense GX semantics; host material IDs are a later migrate.  
3. **Texture decode from guest formats** — **A7n:** decode at boundary into A7c host cache + `NativeTexture::Upload`; Vulkan uploads RGBA8 only (A5q cache).  
4. **XF live pointer into `g_gx`** — sealed in **A7a**.  
5. **Geom pointers into Flush `s_verts`/`s_indices`** — sealed in **A7b**.  
6. **Texel pointers into Flush scratch / guest RAM** — sealed in **A7c**; scratch `s_vkTexMip` removed in **A7n**.  
7. **EFB/XFB** — guest-visible PE behaviour; retain compatibility orchestration.

## 5. Vertical slices

**A7a–A7f:** seal XF, geom, textures/samplers, material keys; native shader IR; clear/EFB/XFB facades. Sync submission unchanged.

Always on (no env flag). See A7B–A7F docs and [`A7F_NATIVE_SHADER_IR.md`](A7F_NATIVE_SHADER_IR.md).

## 6. Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--list-vulkan-devices` | `[0] NVIDIA GeForce RTX 3080` |
| `--vk-smoke` | 60 clear frames presented |
| 90s `a5q` unopt smoke | `renderer backend: vulkan`; ~536k draws / 1801 XFB; `unsup=0`; no DEVICE_LOST |
| 35s counter smoke | `a7aSubmit=a7aXfSeal=228686` at 1201 XFB; `a7aFail=0`; `a7aXfReuse=0` (Flush retargets `g_gx.xfmem` each draw) |
| XF upload log | `xfMemcpyMs≈37` @ 1201 XFB (VK upload); seal adds host snapshot memcpy (logged as `a7aXfSealMiB`) |
| Unit | `scr_a7a_native_render_test` PASS (Linux + Wine MinGW) |

A7a does **not** claim a speedup vs pre-seal Vulkan. Seal cost is one XF snapshot per submit while Flush always points at live `g_gx.xfmem` (`a7aXfReuse` stays 0 until a later milestone keeps the sealed pointer).

## 7. Outstanding limitations

- A5q TR1 outdoor character/HUD visual sign-off still open — A7a does **not** claim visual correctness fixes.  
- TEV keys / blend packing still GX-shaped on the batch.  
- D3D11 Flush still uploads XF from `g_gx` directly (non-primary path); D3D clear/EFB/XFB not on NativeRender.  
- Geom/tex/material seals add host snapshots before existing VK uploads; A5q image retirement unchanged.  
- `VSKey`/`PSKey` remain GX-shaped adapters; Vulkan GLSL consumes `NativeShader::Program` (A7f). D3D11 HLSL still uses keys.  
- `VkGx_LookupEfbCopy` may still hash guest RAM for cross-frame freshness (see A7E ownership doc).

## Related

- [`A7A_GX_COMPATIBILITY_BOUNDARY.md`](A7A_GX_COMPATIBILITY_BOUNDARY.md)  
- [`A7A_NATIVE_RENDERING_MIGRATION_ROADMAP.md`](A7A_NATIVE_RENDERING_MIGRATION_ROADMAP.md)  
- [`A7E_NATIVE_CLEAR_OPERATIONS.md`](A7E_NATIVE_CLEAR_OPERATIONS.md) / [`A7E_NATIVE_EFB_OPERATIONS.md`](A7E_NATIVE_EFB_OPERATIONS.md) / [`A7E_NATIVE_XFB_PRESENTATION.md`](A7E_NATIVE_XFB_PRESENTATION.md) / [`A7E_OPERATION_OWNERSHIP_AND_LIFETIME.md`](A7E_OPERATION_OWNERSHIP_AND_LIFETIME.md)  
- [`A5A_NATIVE_GRAPHICS_ARCHITECTURE_AUDIT.md`](A5A_NATIVE_GRAPHICS_ARCHITECTURE_AUDIT.md)  
- [`A4C_VULKAN_GX_DRAW_PIPELINE.md`](A4C_VULKAN_GX_DRAW_PIPELINE.md)

## A7u

Native Vulkan backend lives under `runtime/render/vulkan/`. GX compatibility translates into sealed native requests; see `A7U_NATIVE_VULKAN_BACKEND.md`.

## A7v

Vulkan is the sole host GPU backend; D3D11 paths are retired. See `docs/A7V_VULKAN_ONLY_RENDERER.md`.
