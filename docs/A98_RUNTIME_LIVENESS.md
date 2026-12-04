# A98 — Runtime Liveness (XFB-paced Tropical Resort hang)

## A97 failure

- Route: `tools/a5q_tr1_enter.txt`, `SCR_A5Q_SCRIPT_BY_XFB=1`, RTX 3080 Vulkan.
- Stall: `A80: watchdog stall at xfb=1293` before `shots-start=1800` / outdoor.
- Clean render counters; `A97-present` `bpWrites≈2.54M` `semanticUp≈138k` `bpInvalid=0`.
- Evidence: `out/a97_repro/`, hang snippet `out/a98_repro/logs/a97_hang_snippet.log`.

## vs A93 / A94

| | A93 / A94 | A97 |
|---|---|---|
| XFB | ≈5.2k–8.2k outdoor (variable) | ≈1293 pre-outdoor (deterministic) |
| Cause (A98) | Separate softlock class | A97 ApplyWord-before-Flush |

## Root causes fixed

### 1. BP Flush-before-Commit (A97 regression)

A97 `ApplyWord` stored BP (including GEN_MODE cull-all) **before** `Render_Flush()`, so pending geometry sealed/discarded under the new cull and PE finish never completed.

**Fix:** `PrepareWord` (no ordinary store) → `Flush` under prior state → `CommitReg`.

### 2. PE status vs incomplete gather

Stalls showed `localW = ringW + 8` with `gpuSleep=1` / empty typed queue — guest polling PE while DrawDone sat in an unpublished gather group.

**Fix:** `PE_Read16` (status/token) calls `GX_FifoPublishPending()` + `GX_SyncGPU()` before returning. Post-fix stalls show `localW == ringW`.

## Instrumentation

Watchdog `A98-liveness:` FIFO watermarks, `cpuWait`/`gpuSleep`, `typedPending`, BP/XF counters — observational only.

## Tests

`scr_a98_*`: flush-before-commit, cull order, prepare/commit mirror, watchdog counters, A97 ownership regression, PE gather publish.

## Runtime (RTX 3080)

Evidence: `out/a98_repro/` (`runs/`, `MEASURE.md`, outdoor shots from r3).

- `--vk-smoke` OK.
- **r3:** 10201 XFBs, outdoor `stg110` ~128s, screenshots, `unsup=0`.
- Further ≥10k repeats stopped early (high wall-time / intermittent softlock). Many runs still stall with drained FIFO + guest VI alive — remaining risk, not the A97 1293 bug.
- Native Windows Vulkan **UNVERIFIED**.

## Remaining risks

Intermittent guest softlock after queues drain (`gpuSleep=1`, no typed pending). May overlap H7 / prior A93–A94 outdoor hangs. PE publish + Flush order do not claim to eliminate that class.
