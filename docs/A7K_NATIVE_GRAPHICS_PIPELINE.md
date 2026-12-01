# A7k — Native Graphics Pipeline

**Date:** 2026-12-01  
**Tip:** extends A7j (`05c1e65`)

## Description

`NativePipeline::Description` is the sealed host-only pipeline identity (`runtime/render/native_pipeline.*`):

| Group | Fields |
|---|---|
| Shaders | `vsKeyHash`, `psKeyHash`, `shader` / `shaderHash` |
| Vertex input | `layout` / `layoutHash` |
| Topology | `NativeDraw::Topology` |
| Raster | `cull`, `frontFaceClockwise` |
| Depth | `depthTest`, `depthWrite`, `depthCompare` |
| Blend | enable, subtract, src/dst factors, ops, `colorWriteMask`, `hasDestAlpha` |
| MSAA | `sampleCount` (always 1 for Colors EFB) |

Stencil is unused on the Sonic Colors path (depth-stencil create info leaves stencil disabled). Polygon mode is fixed fill.

**Not in the key (dynamic):** viewport, scissor — set per draw via `vkCmdSetViewport` / `vkCmdSetScissor`.

**Not in the key (per-draw params):** XF, textures, VS/PS constants (A7d).

## Flow

```
SealGeom → SealDrawCommand → SealTex → SealMaterial → SealPipeline
  → Intern(Description) on GfxDrawBatch::nativePipeline
  → VkGx_Draw: GetOrCreatePipe(*nativePipeline) → VkPipeline
```

## Evidence (RTX 3080, ~35s unopt)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 clear frames on RTX 3080 |
| ~901 XFB unopt | `a7kPipe=70504` `a7kUnique=50` `a7kHit/miss=70454/50` |
| Vulkan pipes | `pipes hit/miss=70454/50`; `pipeKeyMs≈2.1` `pipeLookMs≈14` `pipeCreateMs≈6.5` |
| Failures | `unsup=0`; no DEVICE_LOST |
| Units | A7a–A7k PASS (Linux + Wine) |

A5q outdoor character/HUD visual sign-off remains open. No FPS claim vs A7j.
