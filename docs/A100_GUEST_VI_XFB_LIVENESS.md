# A100 — Guest VI/XFB Liveness (frame-progression softlock)

## Symptom (post-A99)

Intermittent softlock with **legitimate** host GPU idle:

- FIFO watermarks equal, `gather=0`, `typedPending=0`, `gpuSleep=1`
- Host `guest_vi_hz` ≈ 60 (`g_viFieldCount` advances)
- Unique XFB / simulation progress → 0
- Nondeterministic XFB counts (A99: 507–5588; 0/6 ≥10k)

## Classification (A99 stall evidence)

| Case | Meaning | Evidence |
|---|---|---|
| **A** | Guest stops producing XFBs | FIFO drained, no new toXFB/present |
| B | XFBs produced, not consumed | Not observed |
| **C** | VI advances but guest wait/schedule fails | Render thread READY on VI wait queue |
| D | Sequence inconsistency | Not primary |

Every A99 stall: thread `80869488` (prio 14, `fn_8063A4C8` render loop) `state=1` (READY) on `queue=807daf40` (SDA−22904) with lr-chain `OSSleepThread` ← `VIWaitNextRetrace`, while `guest_vi_hz≈60` and a higher-prio thread kept the CPU.

**Working model:** Case **C** → Case **A**. `OSWakeupThread` marked the VI waiter READY, but `SelectThread` was not entered again soon enough for that lower-prio fiber to run.

## Rejected approaches

1. Host-backed `VIWaitNextRetrace` on `g_viFieldCount` without proper yield — starves guest fibers (`toXfb=0`).
2. Host-backed wait with ad-hoc `SelectThread` — still wedged early boot (`xfb=0`, `gather=21`).

## Fix

1. **`VIGetRetraceCount`**: return host `g_viFieldCount`; on EQ spin, `Sched_IdleWait` **then** `ppc_check_irq`.
2. **`VIWaitNextRetrace`**: keep `PPC_ORIGINAL` (OSSleepThread + ISR callbacks); uncapped FrameLoopWait still skips; capture `r13` as `g_viGuestSda`.
3. **`VI::OnEvent`**: on field boundary, mirror `g_viFieldCount` into guest SDA retrace (`r13−22868`).
4. **`OSWakeupThread`**: after waking the VI wait queue (SDA−22904), call `SelectThread(0)` so READY waiters (render loop) get the CPU.
5. Does **not** change A99 GPU idle sleep predicates.

## Tests

| Test | Covers |
|---|---|
| `scr_a100_vi_wait_host_backed_test` | Case C: VI wake must SelectThread |
| `scr_a100_frame_progress_counters_test` | Stage counters + Case A stall hint |
| `scr_a100_case_classify_test` | Case B/C hint bits |

## Runtime (RTX 3080)

Evidence: `out/a100_repro/`. `--vk-smoke` OK; outdoor **r1 = 10201** XFB (`ok_frames`). Further outdoor acceptance runs skipped on request — see `MEASURE.md`. Win Vulkan **UNVERIFIED**.

## Preserved

A99 FIFO/GPU sleep; A98 Flush-before-Commit + PE gather publish; A97 NativeBP; A94 NativeTransform; A5l–A5p defaults; Vulkan-only sync.
