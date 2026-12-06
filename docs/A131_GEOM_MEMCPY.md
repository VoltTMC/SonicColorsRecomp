# A131 — Libc memcpy for VB/IB geom uploads (default ON)

## Problem

Post-A130 outdoor Tropical Resort: `copyMs` ≈ 600 ms (`vbCopyMs` ≈ 360) ties `xfMs` as the
largest draw cost. A5o's `CopyGeomBytes` staged 32-byte loop (`SCR_A5O_VULKAN_GEOMETRY_COPY_OPT`)
was the default for `n ≥ 256` and is slower than libc `memcpy` on this path.

## Change

`SCR_A131_GEOM_MEMCPY` (default ON, opt-out `=0`):

- VB/IB ring uploads use `memcpy`.
- `SCR_A131_GEOM_MEMCPY=0` with A5o geom-copy opt restores the staged loop for A/B only.

## Evidence (RTX 3080 outdoor TR1)

| Metric | baseline (staged) | after (memcpy) |
|---|---:|---:|
| vbCopyMs | ~360 | **~220 (−39%)** |
| copyMs | ~600 | **~460 (−23%)** |
| drawMs | ~3200 | **~3050 (−5%)** |
| unique_xfb | ~15.9 | ~15.9 (noise) |

Evidence `out/a131_repro/`. Tests `scr_a131_*`.
