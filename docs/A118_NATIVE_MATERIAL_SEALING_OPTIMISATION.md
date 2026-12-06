# A118 — Native Material Sealing: Reuse Eligibility and Hot-Path Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A117 LastDrawPacket tex copy skip + retain in-place.  
**Starting SHA:** `c380722b577d42db8955367c8889e5b3425bc278`.

## Objective

Reduce CPU cost of native material sealing without changing guest GX semantics, shader behaviour, material state, pipeline identity, packet contents, or Vulkan execution.

## Post-A117 material sealing (matched TR1 ~80 Mi)

Exclusive native-path timings (do **not** compare with long-window `bodyMs`/`prepMs`/`typedMs`):

| Stage | Mean ms | Notes |
|---|---:|---|
| `execMs` | ~806 | Vulkan Execute (outside seal) |
| `submitSealMs` | ~278 | SealDrawBatch parent |
| **`sealMatMs`** | **~104** | SealMaterial — this milestone |
| `sealPipeMs` | ~81 | A111 sticky ~89% |
| `assembleMs` | ~151 | Outside submitSeal; A117 intact |
| Command / XF / Geom / Tex seal | ~16 / 17 / 14 / 7 | Already optimised |

### Exclusive `sealMatMs` breakdown (baseline, A118 off)

| Substage | Mean ms | Nesting |
|---|---:|---|
| `slotFillMs` | 30.4 | Inside sealMat; **includes** nested `paramMs` |
| `idMs` | 18.1 | HostShaderIdentity sticky (A114) |
| **`paramMs`** | **14.4** | FromLegacyConstants + sticky vs/ps memcmp + sticky refresh |
| `matchMs` | 11.9 | 2-slot ClassifySlotMatch |
| `applyMs` | 6.2 | A114 params-only Apply |
| `irMs` | 5.7 | A112 Program reuse ~100% |
| Unaccounted | ~31 | Prune/timer/misc outside substages |

`paramMs` is nested inside `slotFillMs` — do not add both when summing exclusive work.

## Exact `matAlready` definition

```
matReusePct = matAlreadySealed / (matAlreadySealed + matSeals)   ≈ 9.6%
```

| Symbol | Meaning |
|---|---|
| `matAlreadySealed` | SealMaterial took the already-sealed fast path |
| `matSeals` | Full miss reseal (slot fill + IR/params path) |
| Location | `SealMaterial` in `runtime/gx/native_render.cpp` after `ClassifySlotMatch` + `KeysMatchIdentity` |

Hit requires complete slot equality: vs/ps constants, MaterialSnapshot, raster/pipelineSnap fields, and sealed HostShaderIdentity keys. Flush never pre-fills `hasShaderParams` (A110: vs/ps equality implies derived params).

## Why ~90% miss the already-sealed path

Miss-reason counters (classified during the same match scan — no extra memcmp pass):

| Reason | ≈Share | Meaning |
|---|---:|---|
| **`missVsPs`** | **97.5%** | VSConstants and/or PSConstants differ from every live slot |
| `missRaster` | ~2% | vs/ps matched a slot; viewport/scissor/pipeline/depth/blend differed |
| `missSnap` | ~0.4% | MaterialSnapshot differed after vs/ps matched |
| `missOther` | ~0 | Empty cold slot / key edge |

**Conclusion:** low `matAlready` is genuine per-draw constant churn (FillVS/FillPS), not overly broad invalidation. A102 snap reuse, A112 IR reuse (~100%), and A114 sticky identity remain effective. Inflating `matAlready` with a partial key would be incorrect. A118 therefore targets the **miss path**.

First experiment (bulk memcpy alone + last-slot match order) was **neutral** on `sealMatMs`. Retained as supporting pieces inside the shipped opt after the stronger miss-path change measured positive.

## Selected optimisation — `SCR_A118_MATERIAL_SEAL_OPT` (default-on)

1. **Skip sticky/last-slot param reuse check on `MissVsPs`-all** — match already proved vs/ps differ from every live slot; redundant 736 B memcmp cannot hit. Counter: `matParamReuseSkip`.
2. **Bulk `FromLegacyConstantsInto`** — `VertexParams`/`FragmentParams` are layout-identical to `VSConstants`/`PSConstants` (static_asserted); two memcpys replace field copies; skip full `Parameters{}` zero (overwrite vertex+fragment). Counter: `matParamBulkCopy`.
3. **Last-written slot first** for match scan + **last-slot param reuse** on non-VsPs misses (raster-only) — same equality as A112 sticky, without refreshing a separate 1.5 KiB `StickyMatParams` blob on every miss. Counter: `matMatchLastFirst`.

`=0` restores pre-A118 sticky refresh + field-wise conversion + slot0-first scan (A/B baseline).

### Correctness invariant

- Complete material identity for `matAlready` is unchanged (vs/ps + snap + raster + KeysMatchIdentity).
- MissVsPs skip only elides a reuse probe that cannot succeed; FromLegacyConstants still runs.
- Bulk conversion is byte-equivalent to field-wise (tested).
- Last-slot param reuse requires identical vs/ps blobs (pure function of FillVS/FillPS).
- A102 snapshot gens, A110/A112/A114 semantics, A111 pipeline sticky, Sync Record→Execute unchanged.
- No partial material key; no second material representation; no deferred Execute.

## Measurements (RTX 3080 TR1, ~80 Mi)

Methodology: `tools/a118_tr1_bench.sh`; match nearest `A5e-present` `fifoIn≈80e6`. Means of 3 valid baseline × 3 valid after runs.

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| **sealMatMs** | **104.1** | **99.9** | **−4.1%** |
| **paramMs** | **14.4** | **7.8** | **−45.7%** |
| slotFillMs (incl. param) | 30.4 | 24.0 | −21.1% |
| submitSealMs | 277.6 | 277.1 | −0.2% (noise) |
| assembleMs | 151.1 | 154.9 | noise (not targeted) |
| matReusePct | 9.6% | 9.6% | unchanged (by design) |

A109–A117 reuse preserved: A112 IR 100%; A111 sticky ~88.7%; A116 retain ~69.5%; A114 idSticky ~229k; A117 tex skip intact.

## Tests / builds

- `scr_a118_mat_seal_opt_test` — bulk≡field-wise; matAlready; MissVsPs + paramSkip; raster-only last-slot param reuse; snap/shader change; A112 IR; cold empty
- `scr_a118_draw_state_isolation_test` — consecutive SubmitDraw param isolation under Sync
- `scr_a118_defaults_on_test`
- Regression A118 + A117–A101 + A99–A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p: **217 OK** (214 + 3)
- MinGW + Wine `scr_a118_*`: OK

## Visual / runtime

`unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0` `DEVICE_LOST` not observed.  
Shot `a118_vk_shot_0180.bmp` `b−0.5(r+g)` ≈ −14…−15 (no A105 cyan).  
A81 / A109–A117 behaviour preserved.  
VI/XFB softlock intermittent (A100); A118 does not claim a fix.  
Native Windows Vulkan / iGPU: **UNVERIFIED**.

## Reproduce

```bash
SCR_A118_RUN=1 bash tools/a118_tr1_bench.sh baseline   # A118=0
SCR_A118_RUN=1 bash tools/a118_tr1_bench.sh after      # A118=1
bash tools/a118_tr1_bench.sh compare
```

Evidence: `out/a118_repro/` + `MEASURE.md`.
