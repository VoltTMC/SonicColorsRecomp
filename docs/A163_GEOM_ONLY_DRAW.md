# A163 — VkGx geom-only early entry

## Goal

After A162, sticky Flush still spends most of `thinExecMs` inside `VkGx_DrawPacket`
on shader/tex/pipe resolve even when A5l/A5o/A121 sticky is already hot. A163 skips
that resolve when the sealed `Program*` / `Pipeline*` match the last draw in the
current CB — **XF + desc + geom copy + DrawIndexed only** (DX11-like warm path).

## Changes

`SCR_A163_GEOM_ONLY_DRAW` (default **ON**):

1. After packet validation, `TryGeomOnlySticky` succeeds when:
   - A5l + A5o shader/pipe + A121 tex opts are on
   - sticky shader modules + sticky pipeline object are valid
   - `packet.shader` / `packet.pipeline` equal last successful draw’s pointers
   - `*packet.pipeline == stickyPipeKey`
   - every used map has non-EFB sticky tex (key + sampler; contentHash when both nonzero)
     — A174: `contentHash==0` no longer blocks geom-only
2. On hit: reuse sticky vs/ps modules, tex views/samplers, and pipeline object;
   skip IR hash, `UploadTex`, and `GetOrCreatePipe`.
3. On miss: existing full resolve (warms sticky for the next draw).
4. Clear last Program*/Pipeline* with sticky on every new CB (`InvalidateStickyDesc`).

Opt-out: `SCR_A163_GEOM_ONLY_DRAW=0`.

Does not change VI timing, draw drops, scale, or A143–A148/A147. Clear/EFB/XFB
unchanged. XF upload, descriptor/UBO, VB/IB copy, and bind/DrawIndexed still run.

## Stats

`A163-present: geomOnlyHit=… geomOnlyMiss=… geomOnlyPct=… shMs=… texMs=… pipeMs=…`

## Tests

- `scr_a163_geom_only_draw_test`, `scr_a163_defaults_on_test`
- Linux + MinGW; Wine OK for `scr_a163_*`

## Evidence

Matched a5q / scale 3 / RTX 3080 vs A162 — see `docs/PROGRESS.md` and
`out/a154_phase/s3_a163_*`. No 60 unique claim unless the bench shows it.
