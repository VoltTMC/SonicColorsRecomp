# A101 — GX Submission CPU Optimisation (default-on A5a–A5e)

**Note:** A100 (`8fe34b5`) already covered guest VI/XFB liveness. This performance milestone continues as **A101**.

## Objective

Cut host CPU on the discrete-GPU (RTX 3080) submission path without redesigning native ownership. Target: redundant GX FIFO encode→decode for SDK hot sites already covered by proven A5 adapters.

## Baseline methodology

- Hardware: RTX 3080, CachyOS, `tools/run_nvidia_clean.sh`, `SCR_VK_DEVICE=3080`
- Route: `tools/a5q_tr1_enter.txt`, `--scale 1 --no-vsync`, 90 s
- Counters: `SCR_A5A_PROF=1 SCR_A5B_PROF=1 SCR_A5C_BP_PROFILE=1` (`A5e-present` lines)
- Harness: `tools/a101_tr1_bench.sh` → `out/a101_repro/{baseline,candidate,after}/`
- Compare nearest samples at matched `fifoIn` (~5 Mi / ~70 Mi / ~79 Mi)

## Measured bottleneck

With process defaults **before** A101:

| Cost | Observation |
|---|---|
| FIFO top-level decode | Dominates GX host CPU (`topDecodeMs`) |
| BP category | Largest exclusive cat slice (DL + non-adapted SDK) |
| Imm XF encode/decode | Still on FIFO while A5a remained opt-in |
| A5g–A5k / A5l–A5p | Already default-on; not the unused win |

A5a–A5e adapters existed and were profiled in A5c–A5e, but remained **opt-in** (`=='1'`). Leaving them off forced SDK Pos/Nrm/Tex Imm XF, TEV/blend/Z BP, HOT BP, KSEL, and TexObj through write-gather encode + `RunCommands` decode.

## Selected optimisation

**Promote A5a / A5c / A5d HOT+KSEL / A5e to default-on** (`!= '0'`), same policy as A5g–A5k.

Why highest value:

1. Largest remaining *avoidable* transport cost with proven semantic adapters.
2. Reuses existing typed rings, `afterFifoW` ordering (A84), NativeBP / NativeTransform writers.
3. Single vertical slice — no XF upload, shader, or geometry rewrite.
4. A5f deferred-BP left opt-in (smaller historical win, higher semantic risk).

## Work removed from the hot path

When adapters fire (non-DL-record):

- Skip FIFO packet construction for Imm XF / selected BP / TexObj TX BP.
- `GX_FifoSkipPipeBytes` keeps PI watermarks coherent.
- Typed cmds drain via `ProcessFifoAndTyped` / `GfxNative_TypedReady` (A99-visible).
- DL recording still `PPC_ORIGINAL` → FIFO (guest-visible command stream preserved).

## Before / after (RTX 3080)

See `out/a101_repro/MEASURE.md`. Headline at ~79 Mi `fifoIn`:

| Metric | Baseline (A5a–A5e=0) | After (defaults) | Change |
|---|---:|---:|---:|
| topDecodeMs | 11373 | 9319 | **−18.1%** |
| xfImm ms | 698 | 307 | **−56%** |
| avoided bytes | 306 k | 6.63 M | **×22** |
| directBp | 0 | 557 k | new |

~5 Mi window: topDecode **−24.2%**. No whole-game FPS claim.

## Preserved

A97 NativeBP; A94/A86 NativeTransform; A93 indexed XF; A92/A90/A91 snapshots; A84 ordering; A88/A89 pipeline; A98/A99 FIFO liveness; A81 sticky; A5l–A5p; A5q CLOSED; Vulkan-only sync Record→Execute.

## Tests / builds

| Item | Result |
|---|---|
| `scr_a101_*` (3) | Linux + Wine PASS |
| A100/A99/A98/A97/A94/A93/A86/A87/A83/A5c–A5p/A81 slice | PASS |
| Linux + MinGW app | OK |
| Outdoor r1 ≥3000 XFB | `ok_frames`; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` |

## Softlock / iGPU / Win Vulkan

- Intermittent A100 guest softlock **unchanged** (not addressed here). Candidate forced-on arm stalled @ 1879 XFB once; after 90 s TR1 had 0 stalls; outdoor r1 reached 3k.
- iGPU (610M scale=3 GPU-bound ~37 XFB/s) **not re-measured**.
- Native Windows Vulkan **UNVERIFIED**.

## Related

- `docs/A100_GUEST_VI_XFB_LIVENESS.md` (prior milestone)
- `docs/A83_NATIVE_GX_FRONTEND.md`, `docs/A5A_*` … `docs/A5E_*`
- `docs/NATIVE_RUNTIME_PERFORMANCE_PRIORITIES.md`
