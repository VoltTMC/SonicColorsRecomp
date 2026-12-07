# A148 — Heavy-view guest CPU

A145 already landed. `SelectThread` (`0x80343140`) runs on the host
(`SCR_A145_SELECT_THREAD_OPT`, default on). Its exclusive cost in the heavy
window is about 0.14 ms/frame. That is not the 35 ms guest gap.

## Baseline

`tools/a5q_tr1_enter.txt`, scale 1, vsync off, Vulkan, RTX 3080, `SCR_A147_GPU_FAULT_FIX` left on:

```bash
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a5q_tr1_enter.txt
```

Windows with about 2200–2500 draws/XFB, unique XFB above 20:

| | Unique XFB/s | Guest gap |
|---|---:|---:|
| Before | 28.9 | 34.8 ms |
| After | 29.2 | 34.4 ms |

In-wait stays ~0. FIFO write time stays 0. Draw flush stays about 1 ms/frame. GX-sync stays 0. The lighter part of the same route (about 60–250 draws) is 60 unique XFB/s before and after. No `VK_ERROR_DEVICE_LOST` on the after run (frames reached 4201, draws/XFB ~2500).

`tools/a2g_tr1_enter.txt` after the change, same launch options, no device loss and no stall in a 75s run: ~60–250 draws stayed at 60 unique XFB/s, ~1000 draws was 54–60 (median 56), and the heavy tail (~2100–2500 draws) was 26–29. That matches the pre-change heavy band.

## What the samples show

SIGPROF on the guest thread, heavy-window delta (not the title-screen idle spin):

| Samples | Where |
|---:|---|
| largest | `OSRestoreInterrupts` (`fn_8033FE50`) |
| next | `fn_80342F40` priority-queue update |
| next | `OSWakeupThread` |
| next | `SelectThread` (already native) |
| next | `OSSetThreadPriority` (`fn_80344080`) |

`SelectThread` is not the heavy-view limiter. The recompiled priority update is. `fn_80342F40` requeues a READY thread, stores a RUNNING thread's priority and sets the reschedule flag, or reinserts a WAITING thread ahead of the first strictly worse priority and returns the mutex owner at `[[thread+0x2F0]+8]` when that pointer is set. `fn_80344080` is `OSSetThreadPriority`: priorities outside 0..31 return false; a matching base priority does not touch the queues; otherwise it stores the base priority, walks the mutex list at `thread+0x2F4` (waiter at +0, next node at +0x10), and propagates. A positive suspend stops that walk. `SelectThread(0)` runs only when the reschedule flag is set, still inside the interrupt-disabled window.

The idle thread `fn_803EBF3C` is a `OSWakeupThread` spin. It shows up when no other thread is ready. Making that spin cheaper does not move the VI tick.

## Change

`SCR_A148_PRIO_OPT` (default on, `=0` calls `fn_80344080_impl` / `fn_80342F40_impl`).

`GuestOs_ChangeThreadPriority` and `GuestOs_SetThreadPriority` follow the queue rules above. `OSWakeupThread` disables and restores EE with `ppc_mtmsr` instead of calling the two PPC wrappers, and still returns the EE bit `OSRestoreInterrupts` returned (a missing `r3` there softlocked the guest before the heavy view). A124, A135, A136, A146, and the A147 EFB clamp are unchanged.

`tools/build_generated.py` emits the `ovr_` forwarders from `PPC_OVERRIDE`. This tree's `generated/ppc_recomp.145.cpp` and `ppc_recomp.146.cpp` already forward. `generated/` stays gitignored.

## Result

The matched heavy window did not move by a meaningful amount: 28.9 to 29.2 unique XFB/s, gap 34.8 to 34.4 ms. The recompiled bodies are already C++. Replacing them removes dispatcher branches, not the queue loads, so the frame stays about 35 ms. This is not a 10% throughput gain and not 60 unique XFB/s.

One `SCR_A148_PRIO_OPT=0` run reached the same heavy window (about 28.9 at ~2450 draws) and then the usual end stall. The default-on run that reached ~2500 draws did not stall inside the timeout and did not lose the device.

## Tests

`scr_a148_thread_priority_test`: READY requeue and bitmap, RUNNING priority, WAITING insert-before and owner return, rejected priority, unchanged base priority, suspended thread keeps its effective priority. Linux and Wine. `scr_a144_guest_sched_test`, `scr_a145_select_thread_test`, and `scr_a147_device_lost_latch_test` still pass. CTest has no tests registered (`ctest -N` reports 0), so the full suite was not run.

## Still open

The heavy gap is still ~35 ms and is spread across recompiled guest code plus this scheduler cluster. Win Vulkan / iGPU unverified. A guest VI softlock at the end of a heavy view is still the known stall, separate from device loss.
