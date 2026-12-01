# A7a — GX Compatibility Boundary

**Purpose:** State what must stay Wii-shaped, what is translated once into host form, and what the Vulkan backend is allowed to see.

## Contract object

`GfxDrawBatch` (`runtime/gx/gfx_draw.h`) + seal/submit (`runtime/gx/native_render.h`).

Vulkan records draws from a sealed batch and executes clear/EFB/XFB from sealed
`Native*Request` values (A7e). It must not:

- Interpret GX FIFO / display-list bytes  
- Inspect guest PPC `GX*` structures  
- Read mutable `g_gx` (including `g_gx.xfmem`) during `VkGx_Draw` / clear / EFB copy / XFB present  
- Hold pointers into guest RAM past the synchronous submit return (rings/uploads copy first)  
- Dereference guest VAs on the sealed clear / EFB-copy / XFB-present paths

## Ownership rules (draws)

| Field | Lifetime | Rule |
|---|---|---|
| `verts` / `indices` | NativeRender geom slot until reuse (A7b); VK copies during Sync submit | Host snapshot; immutable for lease |
| `tex[]` pixels / sampler / `nativeUpload` | Host pixel cache + `NativeTexture::Upload` (A7c/A7n) | Shared by `(key,contentHash)`; GX decode at boundary only |
| `xfmem` | Host snapshot arena after seal | Independent of later `g_gx` / guest mutation |
| `vsKey` / `psKey` | Shared host shader-identity cache (A7d) | Equality via `memcmp`; hash accelerator only |
| `nativeShader` | Interned `NativeShader::Program` (A7f) | Typed IR; GLSL gen must not read GX keys |
| `nativeVertexLayout` | Interned `NativeVertex::Layout` (A7g–A7i) | Packed stream schema; VK VI from layout |
| `nativeDraw` | Interned `NativeDraw::Command` (A7j) | List topology + U32 index ranges; no GX prim |
| `nativePipeline` | Interned `NativePipeline::Description` (A7k) | Immutable pipe identity; VK creates from this |
| `NativeDrawPacket` | Assembled after A7a–A7k seals (A7l) | Authoritative Vulkan draw input (`VkGx_DrawPacket`) |
| `NativeEfbCopyLookup` | Boundary dest-RAM fingerprint (A7m) | VK EFB cache freshness; no PhysPtr in backend |
| `NativeTexture::Upload` | Boundary decode → host RGBA8 (A7n) | VK staging/upload; no GX format decode in backend |
| `NativeShader::Parameters` | FillVS/PS → FromLegacyConstants (A7o) | VK dynUbo via GpuVertex/FragmentUbo serialize |
| `NativeResource::Layout` / `Bindings` | FromProgram + sealed tex (A7p) | VK DSL + sticky/usedMaps; no live GX tex units |
| `NativeLifetime::RetainTable` | Assemble retain ids+gens (A7q) | CPU retain contract; A5q fences govern Vk destroy |
| `NativeRender::FrameCommand` | Record sealed ops in order (A7r) | VK ExecuteFrameCommand; Sync immediate execute |
| `NativeRenderTarget::Target` | Seal primary EFB attachments (A7s/A7t) | Exact AttachmentRefs retained; VK resolves id+gen (no primary singleton) |
| `verts` (post-seal) | Packed bytes in A7b arena (A7h/A7i) | A7i writes packed at decode; seal adopts |
| `indices` (post-seal) | Host U32 in A7b arena (A7b/A7j) | Expanded from GX prims; validated vs verts |
| `vs` / `ps` + blend/depth/cull/vp | Per-draw material slot (A7d); pipe fields also in A7k | Independent when identities are shared; vp/scissor stay dynamic |
| Resource handles inside VK | Frame/fence lifetime | Host-owned (`VkGx` caches); retirement after fences (A5q) |

## Compatibility front-end (above the boundary)

Keep here while guest semantics require it:

- Write-gather FIFO, PI watermarks, PE token/finish  
- Display-list record/playback (`0x40`)  
- CP / BP / XF register decode into `g_gx`  
- Vertex attribute layout from VAT/CP → `NativeVertex::Layout` (A7g)  
- TEV/BP → `VSKey`/`PSKey` generation  
- Texture format decode (CMPR/CI/etc.)  
- EFB copy triggers and XFB present orchestration (parameter capture → NativeRender)  
- Optional `PPC_OVERRIDE` direct adapters that still update `g_gx` in FIFO order (A5a–A5k)

## Backend (below the boundary)

`VkGx_*` may consume only host-owned batch fields, sealed `Native*Request` / `GfxEfbCopyRequest` values, and its own Vulkan objects (pipelines, descriptors, images, buffers, fences). Backend-specific `Vk*` types stay out of the GX compatibility API (`native_render.h` / `gfx_draw.h`).

## Frame ops still depending on GX-shaped state (above the facade)

| Op | Captured at boundary | Vulkan sees |
|---|---|---|
| Clear | BP PE clear regs → `NativeClearRequest` | Host colour/depth/mask/rect |
| EFB→tex | BP copy ctl → `NativeEfbCopyRequest` + RAM fingerprint | Host rect/fmt/key/fingerprint |
| XFB present | Copy rect → `NativeXfbPresentRequest` | Host EFB rect (blit) |
| EFB lookup freshness | (retained) guest RAM hash in Lookup | Cache miss → decode path |

## Ordering

Guest-visible order is preserved by the GX thread: state updates flush pending geometry; `SubmitDraw` is synchronous w.r.t. command recording for that draw. Sealing XF does not reorder draws.

## Unsupported / fallback

Missing shader keys, device-lost, oversized draws: existing `VkGx_Draw` / FlushVulkan behaviour (notes, latches, logs). No new opt-in flags.

## A7u

Native Vulkan backend lives under `runtime/render/vulkan/`. GX compatibility translates into sealed native requests; see `A7U_NATIVE_VULKAN_BACKEND.md`.

## A7v

Vulkan is the sole host GPU backend; D3D11 paths are retired. See `docs/A7V_VULKAN_ONLY_RENDERER.md`.
