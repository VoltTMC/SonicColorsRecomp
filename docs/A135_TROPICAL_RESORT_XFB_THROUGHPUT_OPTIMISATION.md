# A135 — Tropical Resort XFB throughput: PresentXfb wait defer

## Problem

Outdoor Tropical Resort remained ~15–16 unique XFB/s after A129–A134. Profiling
attributed residual PresentXfb cost to:

| Component | ~ms / XFB (A134 after) | Notes |
|---|---:|---|
| Safe-chain draw-fence wait (`presentDrawFlushNs`) | ~3.8 | Required before Acquire/SubmitPresent |
| `Vk_WaitLastSubmit` (`presentWaitNs`) | ~1.5 | CPU wait for present CB / inFlight fence |
| Record / acquire / blit / retire | ~2.3 | Remainder of Present wall |
| Nested DL decode (`nestDecodeMs`) | ~5.8 | GX-thread inclusive DlCall wall |

`nestDecodeMs` and Present run **serially on the GX thread** but are not simply
additive with inclusive BP timers (BP inclusive overlaps Present via 0x52).

## Critical-path diagnosis

1. **Guest unique XFB rate** tracks GX-thread cycle time for decode → draw → Present.
2. `Vk_WaitLastSubmit` at Present **end** blocked the GX thread after queue submit
   even though the next ~tens of ms of FIFO decode/draw usually finish the present
   fence for free.
3. Same-queue submit order already serialises EFB write vs present blit; the CPU
   wait is only required before **reusing** `s_presentCmd` and for A7y/GPU_TS
   readback.
4. Nested DL decode remains a large exclusive CPU cost (~5–6 ms/XFB) but was left
   as the A136 baseline after A135 removed the avoidable present-end wait.

## Optimisation (default ON)

`SCR_A135_PRESENT_WAIT_DEFER` (opt-out `=0`):

1. After `Vk_SubmitPresent`, **do not** wait the present fence unless A7y swap dump
   or GPU timestamp resolve needs completed present work.
2. Mark `s_presentCbInFlight` and return to GX decode/draw while the GPU presents.
3. On the **next** `PresentXfb` entry, `Vk_WaitLastSubmit` before
   `vkResetCommandBuffer(s_presentCmd)` (ownership / CB reuse invariant).
4. `vkGetFenceStatus` fast path: skip `WaitForFences` when already signaled
   (entry wait and draw-fence waits).

### Correctness invariant

- Present CB is never reset while in flight.
- Draw completion before present submit remains (A124 safe chain).
- EFB lifetime vs present blit remains queue-ordered (same graphics queue).
- Fence-ordered resource retirement and shutdown `DeviceWaitIdle` unchanged.
- A7y / `SCR_A4M_GPU_TS` force end-of-present wait when active.

## Matched outdoor results (RTX 3080, `tools/a135_tr1_bench.sh`)

| Metric | baseline (defer=0) | after (defer=1) |
|---|---:|---:|
| unique_xfb (r1/r2/r3) | 14.6 / 15.9 / 14.6 | 15.6 / 15.6 / 15.2 |
| host `present` ms (status) | ~11.8–12.7 | ~10.3–11.1 |
| `presentWaitMs` cumulative | ~1700–1990 | **0.0** |
| `entryWaitMs` | 0 | **0.0** (always ready) |
| `presentDeferHits` | 0 | = present count |
| `drawFlushMs` / present | ~3.7–4.3 ms | ~3.6–4.0 ms (unchanged class) |
| nestDecode (kept as baseline) | ~5.8–6.0 ms/xfb | unchanged |
| A133/A134 | preserved | preserved |
| DEVICE_LOST | none | none |
| Softlock | none in 3 baselines | 1 discarded after_r3 (known A100); redo OK |

Unique XFB/s did **not** reach 60 — present-end wait was ~0.6 ms/XFB of a
~62 ms GX cycle. A135 still lands: it removes avoidable GX blocking and proves
the remaining Present cost is **draw-fence wait** plus **nestDecode**.

## Tests / builds

- `scr_a135_defaults_on_test`, `scr_a135_present_wait_defer_test`
- Full regression list: `out/a135_repro/regression_targets.txt` (250 OK)
- Linux + MinGW build; Wine A135 tests OK
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
SCR_A135_RUN=1 tools/a135_tr1_bench.sh baseline   # SCR_A135_PRESENT_WAIT_DEFER=0
SCR_A135_RUN=1 tools/a135_tr1_bench.sh after      # default defer ON
tools/a135_tr1_bench.sh compare
```

Evidence: `out/a135_repro/`, `out/perf_60fps_tropical/a135/`.

## Next (A136)

Largest remaining GX critical-path costs:

1. **Safe-chain draw-fence wait** (~3.6–4.0 ms/XFB) — GPU draw completion.
2. **nestDecode** (~5.8 ms/XFB inclusive) — nested display-list CPU decode.

Prefer A136 nestDecode breakdown + safe opt; do not return to descriptor micro-opts.
