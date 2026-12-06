# A122 — BP empty Flush skip

## Summary

A122 removes redundant empty `Render_Flush()` calls from `GX_ApplyBpWord` when no geometry is pending, while keeping the flush barrier whenever pending indices must be sealed under the prior BP/NativeBP state.

Default-on: `SCR_A122_BP_EMPTY_FLUSH_SKIP` (`=0` restores always-flush).  
A5f `SCR_A5F_DEFERRED_BP` remains opt-in and still defers ordinary `Render_OnBP`; A122 does **not** defer OnBP or NativeBP commits.

## Profile (starting point, post-A121 ~80 Mi TR1)

Exclusive A104 BP breakdown (A121 after_r3):

| Stage | Time |
|---|---:|
| `bpDispatchMs` | ~95 ms |
| `bpFlushMs` (nested Flush from ApplyBpWord) | ~1254 ms |
| `bpOnBpMs` (mostly `0x52` / XFB present waits) | ~8358 ms |
| `bpHandlerMs` (inclusive) | ~9989 ms |

A5k showed ~1.23 M empty Flushes vs ~278 k nonempty. Empty Flush skip was already available only under A5f; with A5f off, every changing/special BP paid an empty `Render_Flush`.

## Safety condition

Same predicate as A104 XF empty-flush skip:

`Render_HasPendingDraw()` ≡ `!s_indices.empty()` ≡ Flush nonempty submit gate.

| Pending indices? | Behaviour |
|---|---|
| No | Skip empty `Render_Flush` (A122) |
| Yes | `Render_Flush` before `NativeBP::CommitReg` |

Preserved for every BP write that is not an A5b identical ordinary nop:

- FIFO ordering
- Immediate `NativeBP::CommitReg`
- Immediate `Render_OnBP` (including `0x52` DoEFBCopy / TLUT / TEV E0–E7)
- Side-effect PE finish/token / TX_INVAL paths
- A98 Prepare→Flush→Commit ordering when pending

## Tests

- `scr_a122_bp_empty_flush_skip_test` — empty skip, pending barrier, opt-off, A5b nop, special/trigger empty, ordering
- `scr_a122_bp_flush_ordering_test` — cull-change seal under prior state
- `scr_a122_defaults_on_test` — A122 default ON; A5f remains opt-in
- `scr_a106_efb_xfb_semantics_test` — model updated: empty non-copy skips pre-Flush; DoEFBCopy Flush retained

Linux regression: **230/230 OK**. MinGW + Wine focused A122/A106 OK.

## Matched RTX 3080 results (~80 Mi `fifoIn`)

Three after runs (`SKIP=1`); two matched baselines (`SKIP=0`; `baseline_r3` short/stalled — excluded from means).

| Metric | Baseline (n=2) | After (n=3) | Delta |
|---|---:|---:|---:|
| A122 skipPct | 0% | **86.5%** | — |
| A5k `empty` | ~1.234 M | ~59.5 k | **−95%** |
| `bpEmptyFlushCall` | ~1.358 M | ~183 k | **−86.5%** |
| `bpFlushMs` | ~1391 ms | ~1339 ms | −3.7% (within noise) |
| `topDecodeMs` | ~10592 ms | ~10266 ms | −3.1% (within noise) |

Primary claim: empty BP Flush call volume collapse. No reliable whole-path FPS claim; residual `bpOnBpMs` / XFB present still dominates inclusive BP time.

Gates on after runs: `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0`; no `DEVICE_LOST`.

## Remaining bottlenecks

- `bpOnBpMs` / EFB→XFB present path still dominates inclusive BP category time
- Nonempty BP-triggered Flush (~183 k / ~1.3 s) remains real draw sealing work
- Intermittent VI/XFB softlock unresolved
- Native Windows Vulkan and iGPU **UNVERIFIED**

## Evidence

- `out/a122_repro/MEASURE.md`
- `out/a122_repro/baseline/r{1,2,3}/`, `out/a122_repro/after/r{1,2,3}/` (via `baseline_r*` / `after_r*`)
- `out/a122_repro/COMPARE.txt`, `vk_smoke.log`, `regression_*.log`, `mingw_build.log`, `wine_tests.log`
