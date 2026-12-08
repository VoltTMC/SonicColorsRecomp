# A171 — Multi-UV specialised packed decode

## Goal

A161’s fast path rejected any VAT with `tex[1..7]`, sending multi-UV meshes
through general `DecodeInto`. Heavy TR uses multi-UV; broaden the specialised
loop to TEX0–TEX7 (still no NBT / texMtxIdx).

## Changes

Same `SCR_A161_DECODE_OPT` (default ON): `DecodePackedSimplePosNrmTex0` accepts
all eight tex coords when type/fmt/cnt are valid.

## Tests

- `scr_a171_multi_uv_fast_decode_test`, `scr_a171_defaults_on_test`
