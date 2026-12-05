# A111 — Native Pipeline Seal Reuse

**Status:** shipped on `main` (default-on).  
**Predecessor:** A110 — material seal reuse; `sealPipeMs` remained ~403–433 ms.

## Objective

Cut exclusive CPU cost of `SealPipeline` under A7r Sync without deferred Vulkan execution.

## Post-A110 / A111=0 breakdown (matched ~80 Mi, RTX 3080)

| Stage | Mean ms | Role |
|---|---:|---|
| `sealPipeMs` | ~432 | Full SealPipeline wall |
| `fromBatchMs` | ~214 | `FromSealedBatch` (Description build) |
| `internMs` | ~32 | `Intern` hash + equality (hits ~99.9%) |
| remainder | ~186 | RT lookup, shader/layout hashes, timers |

Intern cache already hits almost always (`a7kHit/miss≈277k/80`). The repeated work is Description construction + Intern lookup, not Vulkan PSO creation.

### StateSnapshot vs Description

| Layer | Where | Already reused? |
|---|---|---|
| `StateSnapshot` | NativeBP `s_live.pipe` via `RebuildPipelineSnap` on pipeline-semantic BP deltas; Flush copies `PipelineSnap()` | Generation-gated rebuild; A111 also skips Flush copy when `PipelineGeneration` unchanged |
| `Description` | `SealPipeline` → `FromSealedBatch` + `Intern` every draw | **Not** reused before A111 |

`PipelineGeneration` advances on CMODE0 / ZMode / GEN_MODE cull / pixel-format semantic changes (`PipelineSemanticChanged`). Material TEV changes do **not** bump it.

## Design

Default-on `SCR_A111_PIPE_SEAL_REUSE`:

1. **Sticky Description reuse** in `SealPipeline` when all identity inputs match the last sealed Description:
   - `pipelineSnap` (full `StateSnapshot` equality)
   - `nativeShader` pointer
   - `layoutHash` + layout content equality
   - `nativeDraw->topology`
   - primary EFB color/depth format + sample count
2. On hit: assign `batch.nativePipeline` to the cached interned Description; skip `FromSealedBatch` + `Intern`.
3. **Flush StateSnapshot copy reuse** when `NativeBP::PipelineGeneration()` matches the last Flush capture (`pipeSnapGenReuse`).

Does **not** omit shader/layout/topology/RT from final identity. Intern equality remains authoritative for new Descriptions.

### Interaction with A110

A110 requires vs/ps constant equality (~9.6% matAlready). A111 Description identity does **not** include vs/ps UBO constants — consecutive draws with the same shader IR + raster state sticky-hit even when material params differ (~88.9% sticky).

## Matched RTX 3080 results

| Run | fifoIn | sealPipeMs | fromBatchMs | stickyPct | submitSealMs | xfImmMs | submitMs |
|---|---:|---:|---:|---:|---:|---:|---:|
| baseline_r1 | 79.6 Mi | 433.7 | 216.6 | 0 | 899.8 | 620.4 | 2053 |
| baseline_r2 | 79.1 Mi | 430.4 | 212.9 | 0 | 896.3 | 622.6 | 2013 |
| baseline_r3 | 80.1 Mi | 432.1 | 213.5 | 0 | 896.3 | 614.0 | 2002 |
| after_r1 | 79.7 Mi | 112.3 | 23.9 | 88.9 | 572.3 | 502.9 | 1659 |
| after_r2 | 79.4 Mi | 110.4 | 23.8 | 88.9 | 571.1 | 488.6 | 1656 |
| after_r3 | 79.5 Mi | 111.7 | 24.1 | 88.9 | 577.8 | 512.2 | 1685 |

Means (baseline → after):

- **sealPipeMs:** 432.1 → 111.5 (**−74%**)
- **fromBatchMs:** 214.3 → 23.9 (**−89%**)
- **submitSealMs:** 897.5 → 573.7 (**−36%**)
- **stickyPct:** 0 → **88.9%**
- **pipeSnapGenReuse:** ~255k Flush copies skipped
- **xfImmMs:** 619.0 → 501.2 (**−19%**, Flush barrier side-effect)

A110 matReuse ~9.6%, A109 XF reuse ~66% preserved.

## Lifetime / correctness

- Sticky holds an interned immutable `Description*`; earlier packets keep their pointers.
- Changing blend/depth/cull/shader/layout/topology/RT forces a sticky miss.
- Shared `s_xfSnap` + 2-slot geom unchanged — deferred Execute still unsafe.
- A91 sticky Intern test accepts Intern hit **or** A111 sticky reuse.

## Tests / builds

- `scr_a111_pipe_seal_reuse_test` — sticky hit/miss, blend/shader changes
- `scr_a111_pipe_snap_gen_reuse_test` — StateSnapshot field identity + gen-reuse API
- `scr_a111_draw_state_isolation_test` — S0/S1 Description + XF isolation + Sync SubmitDraw
- `scr_a111_defaults_on_test`
- Regression A111–A101 / A99–A97 / A94–A87 / A81 / A83–A86 / A7f–A7j / A5g–A5p (218 OK)
- MinGW + Wine A111 tests OK

## Visual / platform

- Shots 0180–0200: `b−rg` ≈ −14 (no A105 cyan wash)
- A81 sticky-state path unchanged
- A100 VI/XFB softlock intermittent
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Remaining bottlenecks

1. `submitExecMs` / Vulkan Sync (~800 ms)
2. `sealMatMs` (~320 ms) — A110 already at ~9.6% TR1 reuse
3. Residual sticky misses (~11%) when shader/layout/raster change
4. BP inclusive path still dominates topDecode category time

## Evidence

`out/a111_repro/baseline_r{1,2,3}/`, `after_r{1,2,3}/`, mirrored under `baseline/r*`, `after/r*`.
