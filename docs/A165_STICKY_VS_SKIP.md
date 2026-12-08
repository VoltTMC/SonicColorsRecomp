# A165 — Sticky FillVS skip

## Goal

A160 sticky prep always called `FillVSConstants`, so VS bytes (and thus
`paramGeneration`) churned even when XF mem generation was unchanged. That kept
A128 desc `stickyFull` ~37% and left `descMs` large after A163/A164. A165 reuses
the last FillVS output when XF gen is stable.

## Changes

`SCR_A165_STICKY_VS_SKIP` (default **ON**):

1. On A160 full sticky prep hit, if XF mem generation matches the last FillVS,
   copy prior `vs` / flipX/Y and skip `FillVSConstants`.
2. Live viewport/scissor and `FillPSConstants` still run every draw.
3. Counters: `vsSkip` / `vsFill` + `A165-present` log.

Opt-out: `SCR_A165_STICKY_VS_SKIP=0`.

## Tests

- `scr_a165_sticky_vs_skip_test`, `scr_a165_defaults_on_test`

## Evidence

Matched a5q — see `docs/PROGRESS.md` and `out/a154_phase/s3_a164_*` (A164+A165).
