# A112 — Native Draw Preparation Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A111 sticky pipeline Description reuse; `sealPipeMs` cut −74%, `submitSealMs` still ~574 ms.

## Objective

Cut the next largest exclusive CPU cost inside submission sealing under A7r Sync, without deferred Vulkan execution or ownership changes.

## Post-A111 exclusive breakdown (matched ~80 Mi, RTX 3080)

| Stage | Mean ms | Role |
|---|---:|---|
| `sealMatMs` | ~320–340 | Dominates remaining `submitSealMs` |
| `sealPipeMs` | ~111 | A111 sticky residual |
| `assembleMs` | ~172–176 | Packet assemble (outside SealDrawBatch) |
| `sealGeomMs` | ~57 | Packed geom |
| `sealXfMs` | ~16 | A109 gen reuse ~66% |
| `submitSealMs` | ~574–590 | SealDrawBatch wall |
| `submitExecMs` | ~800 | Vulkan Sync — not sealing CPU |

A112 baseline instrumentation (A112=0) split `sealMatMs`:

| Substage | Mean ms | Notes |
|---|---:|---|
| `irMs` | ~185 | `FromMaterialSnapshot` + Intern |
| `paramMs` | ~15 | `FromLegacyConstants` |

`matShare/matSeals` ≈ **99.96%** while A110 `matAlready` stays **9.6%** at the TR1 enter window. MaterialIsSealed misses on vs/ps/viewport/scissor/pipeline extras, but almost every miss already shares a `HostShaderIdentity` — so IR rebuild was redundant.

Param sticky reuse only ~2.3% on this workload (vs/ps change nearly every miss). IR cache is the measurable win.

## Selected optimisation

Default-on `SCR_A112_MAT_MISS_REUSE`:

1. Cache interned `NativeShader::Program*` on `HostShaderIdentity` (pure function of `MaterialSnapshot`).
2. On SealMaterial misses that share an identity, assign `id->program` and skip `FromMaterialSnapshot`+Intern (`matIrReuse`).
3. Sticky memo of last `FromLegacyConstants(vs,ps)` when vs/ps memcmp-equal (`matParamReuse`).
4. Preserve A110 `MaterialIsSealed` / ApplyMaterialSlot path unchanged.
5. `=0` always rebuilds IR/params on every full seal (baseline arm).

Does **not** merge material and pipeline generations. Does not weaken final Description identity or A111 sticky keys.

## Matched RTX 3080 results

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| sealMatMs | 339.5 | 164.9 | **−51%** |
| irMs | 184.7 | 5.9 | **−97%** |
| submitSealMs | 589.9 | 422.6 | **−28%** |
| irReusePct | 0 | **100%** | |
| A110 matReusePct | 9.6 | 9.6 | preserved |
| A111 stickyPct | 88.9 | 88.8 | preserved |
| A109 XF reusePct | 66.3 | 66.3 | preserved |

Evidence: `out/a112_repro/` + `MEASURE.md`.

## Lifetime / correctness

- Program pointers are interned immutable IR; earlier packets keep their pointers.
- Sticky params are value-copied into MaterialSlot / batch — later draws cannot mutate earlier sealed params.
- Shared `s_xfSnap` + 2-slot geom unchanged — deferred Execute still unsafe.
- A110 consecutive identical Flush-style batches still hit `matAlready`.

## Tests / builds

- `scr_a112_mat_miss_reuse_test` — viewport miss reuses IR+params; vs change rebuilds params; snap change rebuilds IR; A110 intact
- `scr_a112_draw_state_isolation_test` — consecutive params isolation + Sync SubmitDraw
- `scr_a112_defaults_on_test`
- Regression A112–A101 / A99–A97 / A94–A87 / A81 / A83–A86 / A7f–A7j / A5g–A5p (**221 OK**)
- MinGW + Wine A112 tests OK

## Visual / platform

- Shots 0180–0190: `b−rg` ≈ −31 (no A105 cyan wash; matches A111 after regime)
- A81 sticky-state path unchanged
- A100 VI/XFB softlock intermittent (after_r3 first attempt stalled early; retry matched)
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Remaining bottlenecks

1. `submitExecMs` / Vulkan Sync (~800 ms)
2. Residual `sealMatMs` (~165 ms) — mostly non-IR bookkeeping + rare cold IR
3. `assembleMs` (~175 ms) — BuildBindings / retains / RT seal
4. `sealPipeMs` residual (~115 ms) sticky misses
5. Flush `prepMs` (~430 ms) outside SubmitDraw
