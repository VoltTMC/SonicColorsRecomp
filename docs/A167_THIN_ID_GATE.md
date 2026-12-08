# A167 — Thin Flush without sticky-prep gate

## Goal

A162 only attempted thin SubmitDraw on A140 sticky prep hits (~50–70% of
draws). DX11 Flush was always a direct bind path when GPU state matched.
Scissor/offset BP churn alone forced full Seal→Assemble→Record even when
mat/pipe/tex were unchanged.

## Changes

Still `SCR_A162_THIN_FLUSH` (default **ON**):

1. `thinFlushCandidate = !a160TexPartial` (sticky prep no longer required).
2. SubmitDraw accepts thin only when mat/pipe generations match the last
   successful SubmitDraw **and** vs/ps keys + `ThinTexKeyMatches` + packet-stable
   gates pass (blend/Z pipe changes are not in shader keys).
3. **A168:** tex-gen is not part of the id gate — `ThinTexKeyMatches` covers map
   identity, so TX_INVAL gen bumps no longer force full Seal→Assemble.
4. Tex-partial still takes the full SealTex path.

## Tests

- `scr_a167_thin_id_gate_test`, `scr_a167_defaults_on_test`
- Updated `scr_a162_thin_flush_test` candidate gate
