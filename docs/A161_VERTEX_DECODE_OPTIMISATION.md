# A161 — Vertex decode optimisation (PackedSink + specialised path)

## Goal

Cut exclusive `drawCat` / nestDecode CPU after A160. Heavy `GXDrawDone` was
still ~25 ms with Flush prep sticky at ~73%; vertex decode remained the largest
remaining serial cost inside CallDisplayList / draw opcodes.

## Changes

`SCR_A161_DECODE_OPT` (default **ON**):

1. **Skip per-vertex `PackedSink` memset** — `GeomAppendPacked`’s
   `vector::resize` already value-initializes new bytes; the second memset was
   a full extra pass over every packed vertex.
2. **Specialised packed decoder** for simple POS (+ optional NRM/TEX0/colors),
   direct or indexed, any numeric GX fmt, optional `posMtxIdx`; no NBT /
   extra UVs / texMtx. Direct packed writes (no PackedSink in the loop).

Opt-out: `SCR_A161_DECODE_OPT=0`.

## Stats

`A161-present: fastDraws=… fastVerts=… slowDraws=… slowVerts=… fastPct=…`
under native prof (`SCR_A5A_PROF`).

## Tests

- `scr_a161_decode_opt_test`, `scr_a161_defaults_on_test`
- Prior + 2 regression bins
- Linux + MinGW; Wine OK for `scr_a161_*`
- Win Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 SCR_A151_TRACE=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 3 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a5q_tr1_enter.txt
```

Evidence: `out/a154_phase/s3_a161_*`.

## Next

If DrawDone still >12 ms: broaden specialised VAT coverage (posMtx / multi-UV),
DL structured replay, or SubmitDraw exec CPU — not VI/picture tricks.
