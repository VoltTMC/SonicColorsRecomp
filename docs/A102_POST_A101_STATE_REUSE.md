# A102 — Post-A101 profiling and native state reuse

**Status:** landed on `main`  
**Base:** `82047a6` (A101)  
**Related:** `docs/BLACK_KNIGHT_PERFORMANCE_COMPARISON.md`, `out/a102_repro/`

## Objective

After A101 default-on A5a–A5e typed GX adapters, measure remaining BP / material-capture CPU and land the safest high-value reuse optimisation without weakening NativeBP / NativeTransform ownership.

## Baseline methodology

- Workload: Tropical Resort 1 outdoor (`tools/a5q_tr1_enter.txt`), scale=1, RTX 3080, 90 s.
- Harness: `tools/a102_tr1_bench.sh` (`baseline` | `a5f_on` | `mat_on` | `after`).
- Post-A101 defaults on; baseline forces `SCR_A102_MAT_REUSE=0` and `SCR_A5F_DEFERRED_BP=0`.
- Three runs per arm where possible; softlock-short runs reported honestly.
- Evidence: `out/a102_repro/{baseline,after,candidate_a5f,*_rN}/` + `MEASURE.md`.

### Post-A101 hotspot (baseline_r2 @ ~79 Mi fifo)

| Category | ms (window) | Notes |
|---|---:|---|
| topDecode | 9669 | still dominant |
| bp | 8176 | BP decode/apply |
| draw | 490.8 | Flush + submit path |
| mat rebuild wall | 13.6 | subset of draw |

FIFO/BP remains the largest host cost. Material snapshot construction is small but fully redundant when NativeBP/XF gens are unchanged.

## Candidate A — A5f deferred derived BP

### Audit

- `gx_defer.cpp`: opt-in dirty families for empty `Render_Flush` / ordinary `Render_OnBP` skip and historical PS/VS key dirty flags.
- `GX_ApplyBpWord` always `PrepareWord` → (optional empty Flush) → **`NativeBP::CommitReg` immediate** → then maybe skip `Render_OnBP`.
- Ordinary `Render_OnBP` is effectively a no-op for non-EFB/TLUT/konst regs; immediate regs gated by `GxDefer_NeedsImmediateOnBp`.
- Does **not** defer NativeBP semantic updates (A97).

### MEASURE

Matched ~80 Mi: A5f `flushSkip`/`onBpSkip` counts are large, but `topDecodeMs` / `drawMs` are within run noise of baseline. Key coalesce is superseded by generation-gated MaterialSnapshot reuse.

### Decision

**Keep A5f opt-in** (`SCR_A5F_DEFERRED_BP=1`). Do not default-on.

## Candidate B — Generation-gated MaterialSnapshot reuse

### Dependencies of `CaptureMaterialSnapshot`

| Input | Versioning |
|---|---|
| All BP-derived material fields (`FillMaterialBpFields`) | `NativeBP::Generation` (bumps on every changing `CommitReg` / Reset / SyncFromMirror) |
| XF dualTex / texMtxInfo / postMtxInfo / lighting channels | `NativeTransform::RegGeneration` |
| Vertex `s_batchComponents` | explicit key field |
| Texture binds | **outside** MaterialSnapshot (resolved after capture) |
| `SCR_A4I_NO_ALPHA_TEST` / `NO_FOG` | session-constant diagnostics |

### Implementation

- Default-on `SCR_A102_MAT_REUSE` (`!= '0'`).
- On hit: value-copy sealed cache into the draw batch (draw isolation).
- Invalidate: gen mismatch; `Render_InvalidateMaterialSnapCache` on host reset / `GxDefer_InvalidateAll`.
- Counters: `A102-present: matReuse=… matRebuild=… hitRate=… reuseMs=… buildMs=…`

### MEASURE

| Window | Hit rate | Notes |
|---|---:|---|
| ~80 Mi early outdoor | ~6.6% | materials still changing |
| End of 90 s outdoor | ~43% | stable materials |

Avoids repeated `FillMaterialBpFields` + XF reg reads on hits. Absolute `drawMs` delta at ~80 Mi is modest / noisy; **work eliminated is the rebuild count**, not a FPS claim.

### Decision

**Default-on MaterialSnapshot gen reuse** (Option 2).

## Correctness guarantees

- NativeBP / NativeTransform remain authoritative; gens are write-time.
- Sealed snapshot is immutable value data; later BP/XF updates cannot mutate prior draws’ copies.
- Identical BP writes do not bump generation → safe reuse.
- Reset / SyncFromMirror / bulk invalidate clear or bump gens.
- A84/A93/A97/A98/A99 / A5a–A5e defaults unchanged; A5q CLOSED.

## Tests

- `scr_a102_a5f_defaults_on_test` — documents A5f opt-in vs mat-reuse default-on policy.
- `scr_a102_material_snapshot_gen_reuse_test` — NativeBP/XF gen identity, isolation, reset.
- `scr_a102_deferred_immediate_regs_test` — EFB/TLUT/konst remain immediate under A5f.
- Regression: A101/A99/A98/A97/A90–A94/A81/A5g–A5p suites exercised (104 targeted bins OK on Linux).
- MinGW + Wine: three `scr_a102_*` OK.

## Runtime

- `--vk-smoke` OK; after_r2 reached **3001** XFB outdoor with `unsup=0` `a7tAttMiss=0` `a87GxFb=0`.
- Guest VI/XFB softlock still intermittent (A100).
- Native Windows Vulkan **UNVERIFIED**; iGPU **UNVERIFIED**.

## Files

- `runtime/gx/renderer.cpp` — gen-gated `CaptureMaterialSnapshot`, counters, invalidate.
- `runtime/gx/gx_defer.cpp` / `.h` — A5f remains opt-in; invalidate clears mat cache.
- `runtime/gx/gfx_direct.cpp` — log A102 stats with present.
- `runtime/gx/gx_state.h` — `Render_InvalidateMaterialSnapCache` / `Render_LogMatSnapStats`.
- `tools/a102_*`, `CMakeLists.txt`, this doc.
