# A139 — Tropical Resort: nested GX + A124 draw-fence overlap

## Problem

After A138, outdoor unique XFB/s ≈ **16.5–17**. Guest VI ≈ 60 Hz; host cannot
finish each frame in 16.7 ms.

### Exclusive outdoor budget (A138 after_r1, ~3009 XFBs)

| Stage | ms/XFB | Role |
|---|---:|---|
| `topDecode` (incl nest) | ~19.1 | FIFO + nested handlers |
| `nestDecode` | ~6.6 | Inside topDecode — do not add |
| cat BP inclusive | ~12.1 | Mostly Present/`OnBP` wall |
| Remaining OnBP (= xfb+tex only) | — | A137 removed TEV; ~50k = EFB copies |
| `bpFlushMs` | ~2.4 | Non-empty Flush before BP Commit |
| cat Draw | ~3.8 | Nested draw seal/handlers |
| A124 `drawFlushMs` | ~2.6 | CPU wait on final draw fence |
| Present exclusive CPU | ~0.1 | A138 |
| A136 `rotateWait` | ~0 | Frame slots almost always free |

`bpOnBpMs` still ≈ 9 ms/XFB because it **includes** `PresentXfb` (EFB `0x52`).

## Selected optimisation (default ON)

`SCR_A139_NESTED_DRAW_OPT` — when A136 early submit is on and
`SCR_A136_EARLY_DRAW_CHUNK` is unset, use early-submit **chunk 256** (was 512).

Rationale: with ~800 Vulkan draws/XFB, chunk 512 leaves a large final CB; Present
often waits ~2.5 ms for that fence. Chunk 256 starts GPU earlier so the A124 join
is shorter. Chunk **128** cut `drawFlush` further but unique_xfb regressed (QueueSubmit
tax on the GX thread).

### Correctness invariant

- A124 final draw-fence-before-present-submit unchanged.
- A136 non-blocking rotate; shared XF/desc retained across early submits.
- A135 present-wait defer, A137/A138 unchanged.
- Explicit `SCR_A136_EARLY_DRAW_CHUNK` always overrides.
- Opt-out `SCR_A139_NESTED_DRAW_OPT=0` restores chunk 512.

## Matched outdoor (RTX 3080, A135–A138 ON)

| Metric | baseline A139=0 (chunk 512) | after A139=1 (chunk 256) |
|---|---:|---:|
| unique_xfb r1/r2/r3 | 17.2 / 16.9 / 17.2 | 16.5 / 16.5 / 16.5 |
| unique_xfb avg | **~17.1** | **~16.5** (noise / slight regress; not a win) |
| host present ms | ~5.7–6.4 | **~4.1–4.7** |
| `drawFlushMs` total (~3009) | ~7717–8119 | **~2232–2254 (−71%)** |
| `drawFlushMs`/XFB | ~2.6 | **~0.75** |
| early submits | ~3320 | ~8000 |
| rotateWaitMs total | ~3 | ~8 (still ≪ 0.01 ms/XFB) |
| `xfbMs` total | ~16.4–17.1 s | **~12.6 s** |
| `topDecode`/`nestDecode` | ~19 / ~6.5 | flat class |
| DEVICE_LOST | none | none |

Chunk-128 experiments kept under `out/a139_repro/after_r*_chunk128/` (unique_xfb
as low as 14.9) — not the shipped default.

### Diagnosis

Fence wait is real and was reduced, but **unique XFB/s is still limited by
~19 ms `topDecode` / nested BP flush + draw seal**, not by the remaining
~0.75 ms drawFlush. Further Present/fence micro-opts will not reach 60.

## Tests / builds

- `scr_a139_nested_draw_opt_test`, `scr_a139_defaults_on_test`
- Regression: **258** (A138’s 256 + 2)
- Linux + MinGW; Wine OK
- Win Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
SCR_A139_RUN=1 tools/a139_tr1_bench.sh baseline   # NESTED_DRAW_OPT=0 → chunk 512
SCR_A139_RUN=1 tools/a139_tr1_bench.sh after      # chunk 256
tools/a139_tr1_bench.sh compare
```

Evidence: `out/a139_repro/`, `out/perf_60fps_tropical/a139/`.

## Next (A140)

Attack **exclusive nested BP Flush + draw-handler CPU** (`bpFlushMs` ~2.4,
cat Draw ~3.8, nestDecode ~6.6) — not Present, not TEV OnBP, not early-chunk
tuning without new evidence.
