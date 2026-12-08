# A164 — XF generation upload skip

## Goal

After A163, `xfMs` is the largest `VkGx_DrawPacket` bucket. Imm XF barriers often
re-flush pending draws under the **same** `xfGeneration`, but the packet still
carried `xfDirty` so every draw re-copied ~6.5 KiB into the XF ring (`xfDedup≈0`
on TR). A164 skips that upload when the GPU slot already holds the generation.

## Changes

`SCR_A164_XF_GEN_SKIP` (default **ON**):

1. `SealXf` reuse (same source + generation already in snap) clears `xfDirty` /
   dirty range so thin/full packets do not force a re-upload.
2. `VkGx_DrawPacket` skips `uploadXfSlot` when `s_xfUploaded` and
   `packet.xfGeneration == s_xfLastGen` (even if dirty was still set).
3. Counters: `xfGenSkip` + `A164-present` log.

Opt-out: `SCR_A164_XF_GEN_SKIP=0`.

Does not change VI timing, draw drops, scale, or A143–A148/A147. Generation still
bumps on every real XF write (`MarkXfDirtyRange`); ring wrap / present still
clears `s_xfUploaded`.

## Tests

- `scr_a164_xf_gen_skip_test`, `scr_a164_defaults_on_test`
- Linux + MinGW; Wine OK for `scr_a164_*`

## Evidence

Matched a5q / scale 3 / RTX 3080 vs A163 — see `docs/PROGRESS.md` and
`out/a154_phase/s3_a164_*`. No 60 unique claim unless the bench shows it.
