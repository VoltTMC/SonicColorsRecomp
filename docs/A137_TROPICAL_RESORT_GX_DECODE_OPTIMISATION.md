# A137 — Tropical Resort: GX top/nested decode — TEV OnBP fast path

## Problem

After A136 (early draw submit), unique XFB/s ≈ **16.8**. Exclusive critical-path
breakdown (A136 outdoor `after_r2`, ~3009 XFBs, A136 ON):

| Stage | ms/XFB | Role |
|---|---:|---|
| topDecode (incl nest) | ~18.6 | FIFO + nested handlers |
| nestDecode ≈ DlCall | ~6.1 | Nested BP/draw/XF (not wrapper) |
| cat BP | ~12.0 | Inclusive BP walls |
| bpOnBpMs | ~9.4 | OnBP wall |
| A104-copy xfbMs | ~5.6 | `PresentXfb` (incl residual drawFlush) |
| A104-copy texMs | ~0.27 | EFB→tex |
| bpFlushMs | ~2.3 | Flush before BP Commit |
| drawFlushMs | ~2.6 | A124 final fence (A136 reduced) |
| cat Draw / XF | ~3.5 / ~1.0 | GX draw / XF |

`onBpCall` ≈ **4.33M** (~1437/XFB). Only ~50k are EFB/TLUT copies; the rest are
**changing TEV `0xE0–0xE7`**. Color OnBP is empty after `CommitReg` (PS constants
read `BP(E0–E7)`); konst only needs `g_tevKonst` + `ForceReg(old)`.

A134 already nops identical TEV (~6.5M); remaining changing-TEV OnBP still cost
~**3.7 ms/XFB** of measured `bpOnBpMs` outside Present.

## Optimisation (default ON)

`SCR_A137_TEV_ONBP_FAST` / alias `SCR_A137_GX_DECODE_OPT` (opt-out `=0`):

After Flush + `CommitReg`, for `reg ∈ [0xE0,0xE7]`:

1. **Color** (`bit23=0`): skip `Render_OnBP` (`a137TevColorSkip`).
2. **Konst** (`bit23=1`): latch `g_tevKonst` + `NativeBP::ForceReg(reg, old)` inline
   (`a137TevKonstInline`); skip `Render_OnBP`.

### Correctness invariant

- A134 identical TEV nop still runs first (`nv==old` never reaches A137).
- Color lives in NativeBP after Commit; material seal reads `BP(E0–E7)`.
- Konst lives in `g_tevKonst`; ForceReg restores pre-konst color shadow (same as
  legacy `Render_OnBP`).
- EFB `0x52`, TLUT `0x65`, PE/TX triggers unchanged.
- A133 ordinary OnBP skip, A122 empty flush skip, A136 early submit, A124 fence,
  A135 present-wait defer unchanged.
- A5f deferred BP remains off.

## Matched outdoor (RTX 3080, A136 early submit ON)

| Metric | baseline A137=0 | after A137=1 |
|---|---:|---:|
| unique_xfb r1/r2/r3 | 16.9 / 17.2 / 17.2 | 16.5 / 17.5 / 16.2 |
| unique_xfb avg | **17.1** | **16.7** (noise; not a win) |
| onBpCall | ~5.3–5.6M | **~53k** (−99%) |
| tevColorSkip / konstInline | 0 / 0 | ~1.77M / ~3.65M |
| onBpMs/XFB | ~9.76 | **~8.57** (−1.2) |
| topDecode/XFB | ~20.6 | ~19.9 |
| nestDecode/XFB | ~7.3 | ~7.6 |
| A104-copy xfbMs/XFB | ~5.4 | ~4.3 (Present still dominant) |
| DEVICE_LOST | none | none |

Excluded softlocks (A100) and one weak after_r2 (ux=13.0, redone → 17.5).

## Tests / builds

- `scr_a137_tev_onbp_fast_test`, `scr_a137_defaults_on_test`
- Regression: **254** (A136’s 252 + 2)
- Linux + MinGW; Wine OK
- Win Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
SCR_A137_RUN=1 tools/a137_tr1_bench.sh baseline   # TEV_ONBP_FAST=0
SCR_A137_RUN=1 tools/a137_tr1_bench.sh after
tools/a137_tr1_bench.sh compare
```

Evidence: `out/a137_repro/`, `out/perf_60fps_tropical/a137/`.

## Next (A138)

unique_xfb still ≪ 60. A137 removed TEV OnBP call volume; remaining serial cost is
**PresentXfb / EFB copy path** (~4–5 ms/XFB of bpOnBpMs) plus nestDecode BP flush and
draw-handler work. Follow the post-A137 profile — do not chase further TEV OnBP.
