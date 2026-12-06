# A123 — XF SSBO ring capacity (64 MiB)

## Summary

Tropical Resort outdoor gameplay exhausted the 16 MiB XF SSBO ring (1024×16 KiB slots), forcing mid-frame `FlushReason::Xf` with GPU fence waits (`flushWaitMs`). A123 grows the ring to **64 MiB** (4096 slots) by default.

Default-on: `SCR_A123_XF_RING` (`=0` restores 16 MiB).

## Profile (post-A122 TR1 outdoor)

End-of-run A5m/A5l (A122 after_r1):

| Metric | Value |
|---|---:|
| `flushGeom` | 0 (A5m) |
| `flushXf` | ~451 |
| `flushWaitMs` | ~1156 |
| `peakSlots` | 1024 (ring full) |
| `xfMs` / `drawMs` | ~3324 / ~6368 |
| `unique_xfb` | ~13–14 |
| `draws/xfb` | ~2300–2500 |

Inclusive BP/`bpOnBpMs` remains XFB-present contaminated; the outdoor host FPS limiter after A122 empty-flush skip is XF ring thrash + draw CPU, not empty BP Flush.

## Change

| | Pre-A123 | A123 |
|---|---:|---:|
| XF ring | 16 MiB | **64 MiB** |
| Max slots | 1024 | **4096** |
| Slot stride | 16 KiB (unchanged) | unchanged |
| A5n upload / dedup | unchanged | unchanged |

No change to XF payload size (0x680 floats), bind layout, or A7r Sync Record→Execute.

## Tests

- `scr_a123_xf_ring_test` — 16 MiB flushes under 2400 uploads; 64 MiB absorbs; slot math
- `scr_a123_defaults_on_test`

Linux regression: **232/232 OK**. MinGW + Wine focused OK.

## Matched RTX 3080 results (90 s TR1)

End-of-run means (exclude `baseline_r2` softlock / early stall):

| Metric | Baseline 16 MiB (n=2) | After 64 MiB (n=3) |
|---|---:|---:|
| `flushXf` | ~490 | **0** |
| `flushWaitMs` | ~1140 | **0** |
| `xfMs` | ~3346 | **~785 (−76%)** |
| `drawMs` | ~6473 | **~3896 (−40%)** |
| `peakSlots` | 1024 | ~1701 |
| late `unique_xfb` | ~13.8 | ~14.7 |

Primary claim: eliminate outdoor XF mid-frame flush waits. Modest unique_xfb lift; **not** 60 FPS acceptance.

Gates: `unsup=0` on after runs; no `DEVICE_LOST`. VI/XFB softlock intermittent (`baseline_r2`).

## Remaining bottlenecks

- ~2400 draws/XFB outdoor CPU (desc/copy/shader/seal)
- `presentWaitMs` / draw-flush-before-present (chain still off)
- Inclusive BP OnBP / XFB present path
- Win Vulkan / iGPU **UNVERIFIED**

## Evidence

`out/a123_repro/` — `MEASURE.md`, `COMPARE.txt`, `baseline_r*`, `after_r*`, regression/mingw/wine logs.
