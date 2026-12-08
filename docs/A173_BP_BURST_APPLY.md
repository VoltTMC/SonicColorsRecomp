# A173 — BP burst Apply + drained SyncGPU coalesce

## Goal

Cut exclusive nestDecode / DrawDone CPU after thin Flush method parity (A162–A169)
and A170–A172. Heavy TR still ~20 unique at ~2.4k draws/xfb; BP Apply is ~18k
words/XFB and CP polls call `GX_SyncGPU` while the ring is often already idle.

## Change

1. **`GX_ApplyBpBurst`** (`gx_shadow.cpp`): consecutive FIFO/DL `0x61` packets share
   one `Render_HasPendingDraw` probe. At most one nonempty `Render_Flush` for the
   run; remaining changed words use A122 empty-flush skip without re-probing.
   Per-word `PrepareWord` / `CommitReg` / OnBP / TEV fast path unchanged.
2. **FIFO `0x61`**: when `SCR_A104_BP_DISPATCH` and `SCR_A173_BP_BURST` are on
   (defaults), dispatch calls `GX_ApplyBpBurst` instead of per-word `LoadBP`.
3. **`GX_SyncGPU`**: if already `localW == ringR` and typed queue empty, return the
   GPU lock immediately (no wait / Perf). Opt out with the same env.

## Flags

| Env | Default | Effect |
|-----|---------|--------|
| `SCR_A173_BP_BURST` | ON | Burst Apply + SyncGPU early-out |
| `SCR_A173_BP_BURST=0` | — | Per-word Apply probe; SyncGPU always waits |

Requires A170 `SCR_A104_BP_DISPATCH=1` for the FIFO burst path.

## Stats (prof)

`A173-*`: `runs`, `cmds`, `pendingStart`, `flushes`, `syncHit`, `syncMiss`, `syncHitPct`.

## Correctness

No draws dropped; Flush still happens under prior BP state before Commit when
geometry is pending. Mask / special / trigger / A137 TEV paths unchanged.
No scale / VI / fake-60 changes.

## Tests

`scr_a173_bp_burst_apply_test`, `scr_a173_defaults_on_test`.
