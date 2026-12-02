# A81 — Outdoor Sonic Black-Rectangle Rendering Defect

## Defect

Tropical Resort Act 1 (`stg110`), A5l–A5p default-on: Sonic partially obscured by an
≈104×72 (measured up to ≈104×98) axis-aligned black rectangle in the **guest EFB**
(before XFB / present). Unoptimised outdoor runs: 0 dark centre runs. Isolation:
**A5l alone reproduces**; A5m alone does not; disabling A5o/A5p with A5l on still
reproduces.

## Cause

A5l sticky pipeline / viewport / scissor skip assumed GPU bind state matched the
last **GX** draw. `RecordEfbCopyCommands` binds `s_copyPipe` and sets a (often
small) copy viewport/scissor inside the same recording CB **without** updating
sticky trackers. The next GX draw whose pipe/vp/scissor matched the pre-copy
sticky identity skipped rebinds and kept drawing with the copy pipeline and
copy scissor — leaving a solid black rectangle (≈104×72) where Sonic should be.

Isolation: sticky-descriptor-off still reproduced; bind-skip is required. A5l
alone reproduced; unoptimised outdoor did not.

Secondary hardening: also invalidate sticky on new draw-CB begin (Present /
`EnsureFrameRecording` / `SoftSubmitContinue` / SaveEfbBmp) so bind-skip never
assumes state from a previous CB.

## Fix

Call `InvalidateStickyDesc()` at the end of `RecordEfbCopyCommands` (after the
copy pass mutates pipe/vp/scissor), and when beginning/ending draw CBs as above.
A5l–A5p remain default-on; in-CB sticky reuse between ordinary GX draws is
unchanged. Diagnostic gates: `SCR_A81_A5L_STICKY_DESC=0`, `SCR_A81_A5L_BIND_SKIP=0`.

## Isolation matrix (RTX 3080)

| Config | late_rect (since≥207) |
|--------|------------------------|
| default (all on, pre-fix) | 11/11 |
| unopt | 0/37 |
| onlyL (A5l only, pre-fix) | 4/5 |
| onlyM | 0/5 |
| sticky-desc off (bind skip on) | still broken |
| default post-fix | **0/12** |
| onlyL post-fix | **0/5** |

Matched `xfb_since_stage=507`: before rect mean RGB (0,0,0); after mean ≈(92,154,176),
non-black fraction 1.0 in the former 104×98 footprint.

## Captures

`out/a81_repro/` — `iso/{default,unopt,onlyL,…}`, `compare/before_fix_*`,
`compare/after_fix_*`, `after_fix_default/`. Metric: `tools/a81_black_rect_metric.py`.

## Tests

All `scr_a81_*` unit models OK. Linux + MinGW `SonicColorsRecomp` link OK.
A5l–A5p log as default-on on the fixed outdoor run.

## A5q

**Closed in A82** — see `docs/A82_OUTDOOR_VISUAL_SIGNOFF.md` (161 s outdoor route,
0/316 late A81 rect hits, A5l–A5p default-on). No FPS claims in A81/A82.
