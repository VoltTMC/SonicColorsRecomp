# A133 — Skip no-op Render_OnBP (default ON)

## Problem

`Render_OnBP` only has immediate work for BP `0x52` (EFB/XFB), `0x65` (TLUT), and
`0xE0–0xE7` (konst/color latch). All other registers still paid a call from
`GX_ApplyBpWord` when A5f was off. Inclusive `bpOnBpMs` remains dominated by `0x52`
present waits; this milestone removes the no-op call tax only.

## Change

`SCR_A133_BP_ONBP_SKIP` (default ON, opt-out `=0`):

- Skip `Render_OnBP` when `GxDefer_NeedsImmediateOnBp(reg)` is false.
- NativeBP::CommitReg, Flush barriers, and A5f remain unchanged.
- Does **not** enable A5f deferred BP.

## Evidence (RTX 3080 outdoor)

| Metric | baseline | after |
|---|---:|---:|
| onBpSkipPct | 0% | **27.3%** (~3.9M skips) |
| onBpMs | ~33.2 s | ~32.5 s (still 0x52-dominated) |
| bpHandlerMs | ~41.7 s | ~40.8 s (~−2%) |
| unique_xfb | ~15.9 | ~15.9 |

Evidence `out/a133_repro/`. Tests `scr_a133_*`.
