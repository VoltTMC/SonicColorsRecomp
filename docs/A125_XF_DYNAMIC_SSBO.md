# A125 — XF `STORAGE_BUFFER_DYNAMIC` + DescCacheKey without xfOff

## Summary

Post-A124 outdoor TR descriptor sticky was capped at ~24% because `DescCacheKey` included the XF ring slot offset. Every XF upload (~67% of draws) forced a full `vkUpdateDescriptorSets` miss even when texture views/samplers were unchanged.

A125 maps the host XF `StorageBuffer` slot to Vulkan **`STORAGE_BUFFER_DYNAMIC`**, moves the slot offset to bind-time dynamic offsets `[xf, vs, ps]`, and **omits xfOff from DescCacheKey**. Sticky/partial set reuse then survives XF ring advances.

Default-on: `SCR_A125_XF_DYNAMIC_SSBO` (`=0` restores static XF SSBO offset in the descriptor). Pipeline cache file version bumped to **2** (DSL change).

## Change

| | Pre-A125 | A125 |
|---|---|---|
| XF descriptor type | `STORAGE_BUFFER` (offset baked) | **`STORAGE_BUFFER_DYNAMIC`** |
| Bind dynamic offsets | `[vs, ps]` (2) | **`[xf, vs, ps]` (3)** |
| DescCacheKey | includes `xfOff` | **xfOff forced 0** |
| Shader SPIR-V | unchanged | unchanged |

NativeResource layout Kind remains `StorageBuffer` (host contract); only the Vulkan DSL/pool mapping changes.

## Tests

- `scr_a125_xf_dynamic_ssbo_test` — key identity + dyn offset counts
- `scr_a125_defaults_on_test`

Linux regression: **236/236 OK**. MinGW + Wine focused OK.

## Matched RTX 3080 results (90 s TR1)

Qualifying warm runs (exclude softlocks / cold pipe-cache after_r1):

| Metric | Baseline xfDyn=0 (r2/r3) | After xfDyn=1 (r2/r4) |
|---|---:|---:|
| stickyPartPct | ~23.5% | **~80%** |
| descUp | ~1.79M | **~0.47M (−74%)** |
| updateMs | ~422 | **~141 (−67%)** |
| descMs | ~800 | **~465 (−42%)** |
| drawMs | ~4250 | **~3940 (−7%)** |
| late unique_xfb | ~16.0 | ~16.2 |

`after_r1` paid a one-time pipeline-cache rebuild (`pipeMs` spike after DSL version bump) — not used for the claim. `after_r3` / `baseline_r1` softlocked (discard).

Primary claim: cut outdoor descriptor update cost via XF-dynamic sticky reuse. Modest drawMs; **not** 60 FPS acceptance.

Gates on qualifying after: `unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`, `compatApply=0`, no `DEVICE_LOST`.

## Remaining bottlenecks

- `xfMs` / memcpy still ~860–890 ms
- `copyMs` ~590 ms (`a7bGeomReuse=0`)
- `recMs` ~570 ms
- Present fence `drawFlushMs` wall time
- VI/XFB softlock intermittent

## Evidence

`out/a125_repro/` — `MEASURE.md`, `COMPARE.txt`, `baseline_r*`, `after_r*`, regression/mingw/wine logs.
