# A91 — Native Pipeline Snapshot Capture

## Status

**Shipped on `main`.** GX CMODE0 / ZMode / GEN_MODE cull lower into typed `NativePipeline::StateSnapshot` at Flush (`CaptureStateSnapshot`). `SealPipeline` / `FromSealedBatch` consume the snapshot via `ApplyStateSnapshot` — no BP / `GfxCull` / `LowerBlendState` decode at seal. Schema 3 `Description` identity unchanged. A90 material path, A89–A86, A5l–A5p, A81, A5q CLOSED preserved. Win Vulkan **UNVERIFIED**.

## Pre-A91 paths

**Material (A90):** `GX → CaptureMaterialSnapshot → FromMaterialSnapshot → Intern → packet`

**Pipeline (A88/A89):**
```
BP CMODE0/ZMode + GEN_MODE → GfxDrawBatch (blendMode word, depth bits, GfxCull)
  → SealPipeline / FromSealedBatch → LowerBlendState / FromGfxCull / FromGxDepthCompare
  → Description schema 3 → Vulkan native mappers
```

## A91 pipeline path

```
BP CMODE0/ZMode + GEN_MODE → CaptureStateSnapshot → sealed StateSnapshot on batch
  → (legacy diagnostic fields still mirrored on batch)
  → SealPipeline → ApplyStateSnapshot(snap) → Description schema 3 → Intern
  → Vulkan: NativeBlendFactorToVk / NativeCompareOpToVk / NativeCullModeToVk
```

## StateSnapshot fields

| Field | Source |
|---|---|
| `cull`, `frontFaceClockwise` | GEN_MODE bits 14..15 → `FromGxCullBits` (CW fronts) |
| `depthTest`, `depthWrite`, `depthCompare` | ZMode BP(0x40) |
| `blendEnable`, `blendSubtract`, `*Factor`, `*BlendOp` | CMODE0 via `LowerBlendState` tables |
| `logicOpEnable`, `logicOp` | CMODE0 bits (sealed for identity) |
| `colorWriteMask`, `hasDestAlpha` | CMODE0 update bits + pixel format |
| `sealed` | set at capture |

## Ordering / isolation

Capture runs in Flush after FIFO/SDK BP updates for that draw. Snapshot is value-copied onto the batch; later `g_gx` writes do not affect a sealed Description. Draw isolation: `scr_a91_draw_pipeline_snapshot_isolation_test`.

## Sticky / cache

`Description` schema 3 fingerprint and Intern unchanged. Sticky pipe reuse still keys on sealed Description. Identical snapshots → shared interned Description.

## Final GX-boundary audit

| Location | Status |
|---|---|
| Flush `CaptureStateSnapshot` | **Reads** BP(0x40)/BP(0x41)/GEN_MODE; lowers to typed enums |
| `SealPipeline` / `FromSealedBatch` | **No** `LowerBlendState` / `FromGfxCull` / `FromGxDepthCompare` when snap sealed |
| Vulkan pipe setup | Native mappers only (A88/A89) |
| A90 material | Unchanged (`MaterialSnapshot` → `FromMaterialSnapshot`) |
| Legacy batch `blendMode` / `GfxCull` | Diagnostic / test fallback via `SnapshotFromLegacyBatch` |

Compatibility still interprets guest GX at Flush. Vulkan and seal consume typed native state only.

## Tests / evidence

`scr_a91_*` (9). Regression A90–A87/A7f/A81/A83–A86/A5g–A5p OK. MinGW + Wine A91 OK.  
RTX 3080: `--vk-smoke` OK; TR1 outdoor ~63s `stg110` under `out/a91_repro/` (`unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`, A81 black-rect 0/151). See `MEASURE.md`. No whole-game FPS claim.
