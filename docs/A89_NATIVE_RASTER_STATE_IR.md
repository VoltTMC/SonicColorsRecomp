# A89 — Native Raster State IR (Cull)

## Status

**Shipped on `main`.** GX GEN_MODE cull / Flush `GfxCull` lower to host `NativePipeline::CullMode` at SealPipeline. Vulkan maps `CullMode` via `NativeCullModeToVk` only — no `GfxCullHwMode` / `GfxCull` cast. Schema version **3**. A88 blend/depth, A87 shader IR, A86–A81, A5l–A5p, A5q CLOSED preserved. Win Vulkan **UNVERIFIED**.

## Old path

```
BP GEN_MODE bits 14..15 → GfxCullFromGx → GfxDrawBatch.cull (GfxCull)
  → SealPipeline: static_cast<CullMode>(batch.cull)
  → Vulkan GetOrCreatePipe: GfxCullHwMode(static_cast<GfxCull>(key.cull)) → VkCullMode
```

## New path

```
BP GEN_MODE → GfxCullFromGx → GfxDrawBatch.cull (compat snapshot)
  → SealPipeline: FromGfxCull / FromGxCullBits → host CullMode
  → Description schema 3 (frontFaceClockwise = 1, Colors CW)
  → Vulkan: NativeCullModeToVk(key.cull) + sealed frontFace
```

## Guest → native mapping

| GX GEN_MODE cull | GfxCull (Flush) | CullMode | Vulkan |
|---|---|---|---|
| 0 none | None | None | `VK_CULL_MODE_NONE` |
| 1 cull back | Back | Back | `VK_CULL_MODE_BACK_BIT` |
| 2 cull front | Front | Front | `VK_CULL_MODE_FRONT_BIT` |
| 3 cull all | *(Flush early-out)* | None if sealed | none |

Front faces remain clockwise (`frontFaceClockwise = 1`). Do not invert cull/front-face for GLSL `clip.y` (A4j TR1 sky regression).

Numeric `CullMode` values match prior `GfxCullHwMode` output (D3D11_CULL_* numbering) so sticky identity stays guest-equivalent.

## Direct / FIFO

SDK and FIFO both write GEN_MODE cull into the same BP word; Flush applies `GfxCullFromGx`. Equivalence: `scr_a89_direct_fifo_cull_equivalence_test`.

## Vulkan / cache

Sticky and `PipeKey` (`Description`) compare host `CullMode`. Schema must be **3**. Fingerprint tests flip cull and front-face.

## Final GX-boundary audit (`runtime/render/vulkan/`)

| Dependency | Status |
|---|---|
| Cull / `GfxCullHwMode` | **Removed** from pipe setup (A89) |
| Blend / depth GX tables | **Removed** (A88); sealed factors only |
| Shader sealing | **A90:** `MaterialSnapshot`→`FromMaterialSnapshot` (no GX key round-trip); Vulkan consumes `NativeShader::Program` |
| BP CMODE0/ZMode → SealPipeline | **Remains** at Flush→seal; Vulkan does not decode |
| Mutable `g_gx` during Draw | Not consulted for pipeline identity |
| Diagnostic `SCR_A87_GX_SHADER_FALLBACK` | Opt-in only |

Vulkan is not claimed fully GX-header-free (compat includes via draw packet types); pipeline raster/blend/depth/shader *setup* no longer interprets GX cull/blend/depth enums.

## Tests / evidence

`scr_a89_*` (9); regression A88/A87/A7f/A81/A83–A86/A5g–A5p — 80 Linux unit tests OK.  
MinGW link + Wine: cull translation / winding / no-GX / A88 blend unchanged OK.  
RTX 3080: `--vk-smoke` 60 frames; TR1 `stg110` outdoor under `out/a89_repro/` (`unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, A81 black-rect 0 on late shots). See `out/a89_repro/MEASURE.md`.
