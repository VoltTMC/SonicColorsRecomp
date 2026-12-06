# A132 — VB/IB base bind + DrawIndexed offsets (default ON)

## Problem

Post-A131 outdoor Tropical Resort: `recMs` ≈ 430–455 ms from per-draw
`vkCmdBindVertexBuffers` + `vkCmdBindIndexBuffer` (every draw advances ring offsets).

## Change

`SCR_A132_GEOM_BASE_BIND` (default ON, opt-out `=0`):

- Bind VB and IB at buffer base once per recording CB (sticky while buffers match).
- Encode mesh placement as `firstIndex = ibOff/idxStride` and
  `vertexOffset = vbOff/stride` on `vkCmdDrawIndexed`.
- Misaligned offsets or overflow → legacy per-draw offset binds (counted as fallback).

## Evidence (RTX 3080 outdoor)

| Metric | baseline | after |
|---|---:|---:|
| vbSkip / draws | 0 | **~98%** |
| fallback | 0 | **0** |
| recMs | ~437 | **~350 (−20%)** |
| drawMs | ~3000 | **~2900 (−3%)** |
| unique_xfb | ~15.9 | ~15.9 (noise; one run 17.5) |

Evidence `out/a132_repro/`. Tests `scr_a132_*`.
