# A99 — GPU FIFO Liveness (drained-FIFO softlock)

## Symptom (post-A98)

Intermittent outdoor softlock while FIFO appears drained:

- `ringW == ringR == decodedW` (often `localW` equal too)
- `gpuSleep=1`, `cpuWait=0`, `typedPending=0`
- Guest VI keeps ticking; unique XFB progress stops
- Distinct from A97’s deterministic ~1293-XFB hang (Flush-before-Commit)

A98 evidence: `out/a98_repro/` — one success at **10201** XFB (r3); many stalls with the drained shape above. Some earlier stalls still showed `localW = ringW + 8` (incomplete gather).

## State machine (intended)

| State | Predicate | Wake / next |
|---|---|---|
| GPU active | `ringW != ringR` or typed-ready | `ProcessFifoAndTyped` under `s_gpuLock` |
| GPU sleeping (idle) | ring empty **and** `!TypedReady(decodedW)` | `s_gpuWake` (Publish / `GX_FifoWakeGpu`) |
| FIFO producer waiting | ring full (`localW - ringR >= RING`) | GPU advances `ringR`, signals `s_cpuWake` |
| CPU SyncGPU | wait until `ringR == localW` **and** typed empty | GPU drain + `s_cpuWake` |
| Incomplete gather | `gatherCount != 0` / `localW != ringW` | `GX_FifoPublishPending` (pad+publish) — PE read (A98), SyncGPU (A99) |
| PE finish | BP `0x45` applied on GX thread | `GX_PE_Finish` → PI PE_FINISH |

Invariants enforced by A99:

1. Published FIFO **or typed-ready** work is visible to the idle path (no sleep over typed-ready).
2. Sleep flag is stored **before** the final predicate recheck; wakes are unconditional.
3. `ReserveSlot` must not hold `s_gpuLock` while waiting for typed space.
4. `GX_SyncGPU` waits for typed drain, not only ring catch-up.
5. Genuine idle (`queues empty`, gather complete) may still sleep (2 ms event wait).

## Proven defects

### 1. Typed-ready stranded on empty ring (host)

Direct Imm/BP/idx cmds use `SkipPipeBytes` — they do **not** advance `localW`/`ringW`. Pre-A99 `GpuThread` treated `ringW == ringR` as idle and slept **without** `DrainReady`.

**Before:** enqueue typed BP → `WakeGpu` → GPU loops empty-ring → sleep → `typedPending>0` forever (PE finish never raised).

**After:** empty-ring path calls `GfxNative_TypedReady` / `ProcessFifoAndTyped` before sleep.

### 2. SyncGPU ignored typed queue

`GX_SyncGPU` returned when `ringR == localW`, so PE/`SyncGPU` callers could observe “idle” while typed PE finish was still queued.

**After:** pad via `PublishPending`, then wait until `GfxNative_TypedPending() == 0`.

### 3. Gated wake lost notifications

`Publish` / `GX_FifoWakeGpu` only `Set()` when `s_gpuSleeping` was already true, losing wakes published between the empty check and the sleep-flag store.

**After:** unconditional `Set` when the GPU thread exists; sleep path still rechecks ring + typed-ready after storing the flag.

### 4. ReserveSlot took `s_gpuLock` via SyncGPU while typed full

Held lock blocked the only thread that can drain typed space (especially on an empty ring).

**After:** publish + wake + yield; never take `s_gpuLock` in `ReserveSlot`.

## `gpuSleep=1` legitimacy

When `localW == ringW == ringR == decodedW`, `gather=0`, `typedPending=0`, **`gpuSleep=1` is correct idle** — the GPU thread is not the waiter that is stuck. A98/A99 drained stalls often look like this: guest/VI alive, host queues empty, `peFin=0`. Remaining risk is guest-side wait / interrupt delivery / harness, not a sleeping GPU ignoring published work.

Unpublished gather (`localW > ringW` or `gather != 0`) while sleeping **is** faulty publication; A98 PE read and A99 SyncGPU/`FlushPipe` close that gap on sync paths.

## Tests

| Test | Covers |
|---|---|
| `scr_a99_typed_ready_empty_ring_drain_test` | empty-ring drain vs pre-A99 strand |
| `scr_a99_syncgpu_waits_typed_test` | SyncGPU waits for typed |
| `scr_a99_wake_before_sleep_flag_test` | unconditional wake vs gated loss |
| `scr_a99_reserve_slot_no_gpu_lock_test` | no lock while waiting for space |
| `scr_a99_idle_sleep_legitimate_test` | idle vs faulty sleep predicates |
| `scr_a99_pe_gather_a98_regression_test` | A98 PE publish+sync |

Linux + Wine (MinGW) A99/A98 subset PASS. Regression batch A97/A94/A93/A84/A81/A87/A86/A85/A7f/A7j/A5g–A5p PASS. A5q remains CLOSED.

## Runtime (RTX 3080)

Evidence: `out/a99_repro/` (`logs/`, `runs/`, `outdoor/`, `MEASURE.md`).

- `--vk-smoke`: 60 clears on RTX 3080 (Wayland).
- Three primary XFB-paced TR1 runs + three bounded retries (`tools/a99_outdoor_batch.sh` / allowlisted NVIDIA env):
  - r1@1098, r2@1940, r3@5588 (outdoor ~48s), r4@2083, r5@870, r6@507 — all stall.
  - Every stall: `gather=0 typedPending=0 gpuSleep=1 peFin=0` watermarks equal — **host idle is correct**.
  - **0/6** A99 runs reached ≥10k; A98’s 10201 is not counted. See `MEASURE.md`.
- Native Windows Vulkan **UNVERIFIED**.


## Preserved

A98 Prepare→Flush→Commit; A98 PE gather publish; A97 NativeBP; A94 NativeTransform; A86 XF mem; A93 indexed XF; A92/A90/A91 snapshots; A84 FIFO/typed order; A81 sticky state; A5l–A5p default-on; A5q CLOSED; Vulkan-only sync Record→Execute.

## Remaining risks

Guest softlock with **legitimate** GPU idle (drained queues) may still appear under some outdoor timings (overlap with deferred H7 / harness limits). A99 removes the host stranded-typed / lost-wake / SyncGPU-typed class; it does not claim to eliminate every guest-side no-progress case.
