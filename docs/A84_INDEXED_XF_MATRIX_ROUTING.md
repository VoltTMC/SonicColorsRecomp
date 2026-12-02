# A84 — Indexed XF Matrix Routing and Transform Corruption

## Status

**Fixed on `main`.** Direct indexed XF remains **default-on** (A83). Root cause was typed-cmd drain ordering, not opcode packing.

## Symptom

After A83, models appeared jumbled / swapped transforms (wrong object orientation/position relative to peers) while geometry itself looked intact.

## Root cause

`GfxNative_DrainReady` ran against the **ring publish watermark** *before* `ProcessFifo` decoded those bytes.

Direct `XfIdx` reads `CP_ARRAY_BASE` / `CP_ARRAY_STRIDE` at apply time. When a CP `SetArray` write and a following `GXLoadPosMtxIndx` / `GXLoadNrmMtxIndx3x3` shared one published batch:

1. Pre-A84: typed idx applied first → **stale** CP base → wrong guest matrix rows → swapped/jumbled transforms.
2. FIFO-only path decoded CP then `0x20`/`0x28` in order → correct.

Command field packing (`id*4`, `0x400+id*3`, banks 12/13) matched the DOL; the divergence was **ordering / ownership of CP state at apply**.

## Fix

- Track `s_fifoDecodedW` (absolute decoded FIFO bytes in `s_localW` space).
- `ProcessFifoAndTyped` interleaves: drain typed cmds with `afterFifoW <= decoded`, decode the next GP command(s), repeat.
- `GfxNative_DrainReady` documentation: watermark is **decoded** bytes, not ring copy progress.
- Direct path stays enabled; no return to per-call 5-byte FIFO encode as the permanent solution.

## Tests

`scr_a84_*` suite (equivalence, banks, indices, payload, order, ring wm, fallback, draw seal isolation, vertex idx).

## Runtime (RTX 3080)

- Captures: `out/a84_repro/after/` (stg110 outdoor, direct-on)
- A81 late outdoor black-rect: **0/86** (`xfb_since_stage≥400`)
- `A5g/A83` logged default-on; `unsup=0`; `a7tAttMiss=0`
- Matched ≈80 Mi `fifoIn` (A5a–A5e+prof): A84 default `idxXf≈9.7k` `xfIdx≈254 ms` vs A83 legacy family-off `idxXf=0` `xfIdx≈349 ms` — direct path benefit retained
- Win Vulkan **UNVERIFIED**. A5q remains CLOSED (A82). A5l–A5p default-on.
