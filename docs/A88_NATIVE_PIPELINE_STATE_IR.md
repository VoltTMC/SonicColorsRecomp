# A88 — Native Pipeline State IR (Blend / Depth)

## Status

**Shipped on `main`.** GX CMODE0 / ZMode lower into host-semantic `NativePipeline::Description` fields at SealPipeline. Vulkan maps `BlendFactor` / `CompareOp` only — no `GxBlend*ToVk` / `GxDepthCompareToVk`. Schema version **2**. A87–A86, A5l–A5p, A81, A5q CLOSED preserved. Win Vulkan **UNVERIFIED**.

## Old path

```
BP 0x40/0x41 → GfxDrawBatch (GX-shaped blendMode word + depthCompare bits)
  → SealPipeline → Description stores raw GX factor indices
  → Vulkan GetOrCreatePipe: GxBlendSrcToVk / GxBlendDstToVk / GxDepthCompareToVk
```

## New path

```
BP 0x40/0x41 → GfxDrawBatch (compat snapshot at Flush)
  → SealPipeline → LowerBlendState / FromGxDepthCompare
  → Description: host BlendFactor ×4, BlendOp, LogicOp, CompareOp, colorWriteMask
  → Vulkan: NativeBlendFactorToVk / NativeCompareOpToVk
```

## Native fields (A88)

| Field | Semantics |
|---|---|
| `src/dstColorFactor`, `src/dstAlphaFactor` | Post dest-alpha resolution |
| `blendEnable`, `blendSubtract`, `color/alphaBlendOp` | Blend path |
| `logicOpEnable`, `logicOp` | Sealed for identity; Vulkan leaves logic ops **disabled** (pre-A88 guest-visible) |
| `depthTest`, `depthWrite`, `depthCompare` | Host CompareOp |
| `colorWriteMask` | RGBA bits from Flush / CMODE0 |

## Direct / FIFO

SDK and FIFO both deposit the same CMODE0/ZMode words into `g_gx` BP; Flush snapshots them. Equivalence: `scr_a88_direct_fifo_pipeline_equivalence_test`.

## Vulkan / cache

Sticky and `PipeKey` (`Description`) compare host factors. Fingerprint tests flip each blend/depth field.

## Remaining GX at boundary

- Flush still reads `BP(0x40)` / `BP(0x41)` into `GfxDrawBatch` (compat).
- `BuildVSKey` / `BuildPSKey` → SealMaterial (A87); not part of this slice.
- Cull still uses `GfxCullHwMode` in Vulkan raster setup (not blend/depth).

## Tests / evidence

`scr_a88_*`; regression A87/A7f/A81/A83–A86. RTX: `out/a88_repro/`. See `MEASURE.md`.
