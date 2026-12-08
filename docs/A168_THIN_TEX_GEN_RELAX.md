# A168 — Thin id gate: drop tex-gen requirement

## Goal

A167 required `thinTexGen` to match the last sealed draw. `TX_INVAL` / TLUT bumps
`s_a140TexGen` even when rebound maps keep the same `key`/`contentHash`, forcing
full Seal→Assemble→Record while `ThinTexKeyMatches` would have allowed thin.

## Changes

Still `SCR_A162_THIN_FLUSH`:

1. Thin id gate is mat gen + pipe gen only.
2. Tex identity remains `ThinTexKeyMatches` (usedMaps + key + contentHash).

## Tests

- Updated `scr_a167_thin_id_gate_test`
