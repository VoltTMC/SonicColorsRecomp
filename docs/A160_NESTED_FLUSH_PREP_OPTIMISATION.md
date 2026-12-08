# A160 — Nested Flush prep sticky (XF-mem-agnostic + tex partial)

## Goal

Cut exclusive CPU inside heavy `nestDecode` / `GXDrawDone` by raising
Flush-prep sticky reuse after A140 (~19% hit). Target: heavy DrawDone ≲12 ms
so `fields/xfb hist` collapses toward 1 and unique XFB/s can reach ~60.

## Diagnosis (pre-A160)

Matched a5q / scale 3 / A147: A140 `prepPct≈19%` — XF **mem** generation
churn (character matrices) forced full mat/pipe/tex rebuild on most nonempty
Flushes. `bpOnBpMs` is dominated by EFB copy (0x52), not nestDecode. Leftover
nest cost is Flush prep + draw seal/SubmitDraw + vertex decode.

## Change

`SCR_A160_NESTED_FLUSH_OPT` (default **ON**; requires A140 for prep sticky):

1. **Ignore XF mem gen** for Flush prep sticky match.
2. **Require `NativeTransform::RegGeneration`** so material XF regs
   (chan/texmtx/dualTex) stay consistent with the sealed `MaterialSnapshot`.
3. **Always `FillVSConstants` + live viewport** on sticky hit (proj/viewport
   track matrix/projection writes without killing mat/pipe/tex reuse).
4. **Tex-only partial**: when mat/pipe/xfReg/scissor match but tex sticky is
   not reusable, keep sealed mat/pipe/keys and rebuild tex maps only.
5. **FillPS still always runs** (TEV 0xE0–0xE7 / konst do not bump mat gen).
6. **Dirty-range `SealXf`**: when `s_xfSnap` already mirrors the XF source,
   memcpy only `xfDirtyBegin..xfDirtyEnd` (Vulkan already partial-uploads).
7. **ExpandGx null-skip**: `resize` + raw index writes instead of per-index
   `push_back` for quads/tris/strips/fans.

Opt-out: `SCR_A160_NESTED_FLUSH_OPT=0` restores A140-strict xf mem gen match,
sticky VS/viewport copy, and full `SealXf` memcpy. ExpandGx resize path stays
on (same indices; no flag).

## Stats

`A160-present: full=… texPartial=… miss=… fullPct=… reusePct=…` under
`SCR_A5A_PROF` / native prof.

## Tests / builds

- `scr_a160_nested_flush_opt_test`, `scr_a160_defaults_on_test`
- Regression: prior + 2
- Linux + MinGW; Wine OK for `scr_a160_*`
- Win Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
# matched heavy a5q (A147 defaults):
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 SCR_A151_TRACE=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 3 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a5q_tr1_enter.txt
# prep counters (slower unique):
SCR_A5A_PROF=1 … > out/a154_phase/s3_a160_after.log
```

Evidence: `out/a154_phase/s3_a160_*`.

## Next

If DrawDone still >12 ms: vertex decode + SubmitDraw exclusive (assemble/exec),
then DL packet reuse — not VI/picture tricks.
