# A162 — Thin Vulkan Flush

## Goal

Cut host cost per sticky draw toward the old DX11 Flush shape: **bind once, then
mostly geom/constants + DrawIndexed**. When Flush prep is fully sticky (A140 hit,
not A160 tex-partial), skip material/pipe/tex reseal, packet rebuild, and
FrameCommand bookkeeping — patch geom/XF/params onto the last sealed packet and
call `VkGx_DrawPacket` directly.

## Changes

`SCR_A162_THIN_FLUSH` (default **ON**):

1. `FlushVulkan` sets `batch.thinFlushCandidate = a140PrepHit && !a160TexPartial`.
2. `NativeRender_SubmitDraw` thin path when candidate + sealed `LastDrawPacket`
   identity matches (`vsKey`/`psKey`, `usedMaps` + tex key/contentHash,
   pipeline/shader/resourceLayout/renderTarget still valid, layout compatible):
   - Seal only `SealGeom` + `SealXf` + `SealDrawCommand`
   - In-place patch verts/indices/counts/stride/layout/draw, XF, viewport/scissor
   - Refresh `shaderParams` from live `vs`/`ps` (A112/A118 sticky helpers)
   - A116 retain in-place (geom/XF)
   - `VkGx_DrawPacket` directly (skip Assemble / Record / ExecuteFrameCommand)
3. Else: existing full Seal → Assemble → Record → Execute

Opt-out: `SCR_A162_THIN_FLUSH=0`.

Clear / EFB / XFB stay on the FrameCommand path. VI timing, draw drops, scale,
and A143–A148/A147 are unchanged.

## Stats

`A162-present: thinHit=… thinMiss=… thinPct=… thinSealMs=… thinExecMs=…`
under native prof (`SCR_A5A_PROF`). Misses keep A109 `submitSealMs` /
`assembleMs` / `recordMs` / `execMs`.

## Tests

- `scr_a162_thin_flush_test`, `scr_a162_defaults_on_test`
- Linux + MinGW; Wine OK for `scr_a162_*`
- Win Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 SCR_A151_TRACE=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 3 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a5q_tr1_enter.txt
```

Evidence: `out/a154_phase/s3_a162_*`.

Matched a5q (RTX 3080, scale 3, vsync off): `thinPct=100%` on candidates;
heavy `unique_xfb` ~20–22 (A161 ~20–23); heavy `GXDrawDone` still ~21–24 ms —
host sticky seal/assemble/record cut, but `thinExecMs` remains the wall.

## Next

If DrawDone still high with high `thinPct`: VkGx geom-only early entry inside
`VkGx_DrawPacket` (skip shader/pipe/desc resolve when A5l sticky already hot) —
targets the larger `execMs` / `thinExecMs` bucket.
