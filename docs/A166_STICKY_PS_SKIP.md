# A166 — Sticky FillPS skip

## Goal

TEV colour regs `0xE0–0xE7` (and konst/fog/ind) do not bump `NativeBP`
material generation, so A160 sticky prep still ran `FillPSConstants` every
draw. That churned PS bytes / `paramGeneration` and capped A128 desc
`stickyFull`. A166 fingerprints those BP words + tex dims (+ XF mem gen for
fog/depth viewport floats) and reuses the last PS when unchanged.

## Changes

`SCR_A166_STICKY_PS_SKIP` (default **ON**):

1. Before `FillPSConstants`, hash TEV/konst/fog/ind BP + tex dims + scale + XF gen.
2. On match, copy prior `PSConstants` and skip FillPS.
3. Counters: `psSkip` / `psFill` + `A166-present` log.

Opt-out: `SCR_A166_STICKY_PS_SKIP=0`.

## Tests

- `scr_a166_sticky_ps_skip_test`, `scr_a166_defaults_on_test`
