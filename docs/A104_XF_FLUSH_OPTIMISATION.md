# A104 — Ordinary FIFO XF empty-flush optimisation

## Summary

A104 removes redundant empty `Render_Flush()` calls from ordinary FIFO/display-list opcode `0x10` XF loads when no geometry is pending, while keeping the flush barrier whenever pending indices must be sealed before XF mutation.

Default-on: `SCR_A104_XF_IMM_FLUSH_SKIP` (`=0` restores always-flush).  
Diagnostic only: `SCR_A104_BP_DISPATCH` (default off).

## Starting point

- Parent: A103 (`6f2ae53`) on `main`.
- Matched A103 TR1 still showed large aggregate `topDecodeMs` / `bpMs`, but exclusive NativeBP semantic work was already small.
- A104 attribution established that most of `bpMs` is `Render_OnBP` / XFB-present work, not BP dispatch.

## Original FIFO `0x10` path

```
RunCommands(0x10) → LoadXF → Render_Flush() → NativeTransform::Write* → Render_OnXF
```

`Flush()` submits only when `!s_indices.empty()` (and renderer ready). Otherwise it only clears empty accumulators. Ordinary XF loads therefore paid an empty flush on the common no-pending path.

## Safety condition

`Render_HasPendingDraw()` is exactly `!s_indices.empty()`, matching `Flush()`’s nonempty submit gate:

- Vulkan packed verts always expand into `s_indices` on successful draws.
- Failed expansions abandon packed pending and clear indices.
- `FlushVulkan` binds `NativeTransform::FloatMem()` at seal time, so pending indices must not observe a later XF load.

Therefore:

| Pending indices? | Behaviour |
|---|---|
| No | Skip empty `Render_Flush` (A104) |
| Yes | `Render_Flush` before XF write |

Env `SCR_A104_XF_IMM_FLUSH_SKIP=0` forces the legacy always-flush path for A/B.

Typed Imm XF (`ApplyXf`) is intentionally unchanged (still always flushes). Display-list **recording** is unchanged; DL **playback** of `0x10` uses the same `LoadXF`.

## Ordering guarantees

Preserved:

- A84 FIFO/typed watermarks and interleaved drain
- A93 indexed-XF resolve/execute (A5h empty-skip remains independent)
- A86/A94 NativeTransform ownership
- A90/A91/A92 snapshots
- A97/A103 NativeBP immediate commits + fast path
- A98 Prepare→Flush→Commit; A99 wakeup/drain
- A101 A5a/A5c/A5d/A5e defaults; A102 mat reuse; A5q CLOSED

## Rejected EFB/XFB experiment

Profiling showed `0x52` / `Render_OnBP` / XFB present dominates residual “BP” time. Skipping a second `Flush` inside `DoEFBCopy` (broadly or non-XFB-only) produced earlier soft-stall behaviour in short probes and was **fully reverted**. No production copy-path flush skip remains.

## A103 BP attribution findings

Exclusive FIFO BP dispatch ≈ tens of ms. Aggregate `bpMs` ≈ seconds because it includes:

1. `Render_Flush` inside `GX_ApplyBpWord`
2. `Render_OnBP`, especially EFB copy / XFB present (`0x52`)

See `out/a104_repro/MEASURE.md`.

## Tests

- `scr_a104_xf_flush_skip_test` — empty skip, pending barrier, opt-off, overlap, idx/imm interleave, FIFO packet replay
- `scr_a104_xf_flush_ordering_test` — draw/XF/typed ordering model (A84-style)
- `scr_a104_defaults_on_test` — XF skip default ON; BP dispatch default OFF

Linux regression (A104–A101, A99–A81, A5g–A5p, A7f–A7j): **190/190 OK**.  
MinGW build of app + A104/A103 tests OK. Wine: all six focused exes OK.

## Matched RTX 3080 results

Three baseline (`SKIP=0`) and three after (`SKIP=1`) runs, matched near 80 Mi `fifoIn`:

- **77.8%** of ordinary XF loads skip empty flush (`~280k` skips vs `~80k` calls)
- `xfImmInclusiveMs` mean **−3.5%** (−11.5 ms)
- `topDecodeMs` mean **−0.8%** (−80 ms) — within pstdev (~270–300 ms); **not** a reliable whole-path claim
- Visual outdoor shots under `out/a104_repro/after/`; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `compatApply=0`; no device lost
- `--vk-smoke` path exercised on RTX 3080 (clean exit; uncapped boot progress)

## Remaining bottlenecks

- `bpOnBpMs` / XFB present path still dominates aggregate BP category time
- FIFO top-level decode remains large; further wins need other vertical slices
- Intermittent guest VI/XFB softlock unresolved (A98/A99 preserved)
- Native Windows Vulkan and iGPU **UNVERIFIED**

## Evidence

- `out/a104_repro/MEASURE.md`
- `out/a104_repro/baseline/r{1,2,3}/`, `out/a104_repro/after/r{1,2,3}/`
- `out/a104_repro/vk_smoke.log`, `linux_test_results.txt`, `wine_tests.log`, `mingw_build.log`
