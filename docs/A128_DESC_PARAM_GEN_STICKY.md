# A128 — Descriptor full sticky via sealed `paramGeneration`

## Summary

A127 proved ~44% of outdoor draws could skip dynUbo writes when views/samps + params match, but hashing ~800 B params cancelled the win. A128 assigns a monotonic **`paramGeneration`** when material sealing derives or reuses `shaderParams`, copies it onto `NativeDrawPacket`, and uses a **uint64 compare** for full sticky under A120+A125.

Default-on: `SCR_A128_DESC_PARAM_GEN_STICKY` (`=0` disables).

## Change

| Layer | Change |
|---|---|
| `MaterialSlot` / `GfxDrawBatch` / packet | `paramGeneration` |
| SealMaterial | mint on new `FromLegacyConstantsInto`; copy on vs/ps reuse |
| Vulkan sticky | full sticky when `key` + `paramGeneration` match (skip UBO) |

No SPIR-V / DSL change. A125 XF dynamic SSBO unchanged.

## Tests

- `scr_a128_param_gen_sticky_test`
- `scr_a128_defaults_on_test`

Linux regression: **238/238 OK**. MinGW + Wine focused OK.

## Matched RTX 3080 (90 s TR1)

Qualifying runs (exclude softlocks):

| Metric | Baseline (r1/r3) | After (r2/r4) |
|---|---:|---:|
| stickyFullPct | 0% | **~45.5%** |
| uboBulk | ~2.49M | **~1.34M (−46%)** |
| serMs | ~111 | **~62 (−44%)** |
| descMs | ~524 | **~401 (−23%)** |
| drawMs | ~4191 | **~4000 (−5%)** |
| late unique_xfb | 16.2 | ~16.3 |

Primary claim: restore full sticky without A127 hash tax. Modest drawMs; **not** 60 FPS acceptance.

Gates on qualifying after: `unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`, no `DEVICE_LOST`. Softlock intermittent.

## Evidence

`out/a128_repro/`
