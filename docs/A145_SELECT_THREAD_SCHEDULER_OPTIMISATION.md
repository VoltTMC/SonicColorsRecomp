# A145 — Native `SelectThread`

`fn_80343140` at `0x80343140` is `SelectThread`. `SCR_A145_SELECT_THREAD_OPT` (default on, `=0` calls `fn_80343140_impl`) runs that algorithm on the host. `generated/` is local. `tools/build_generated.py` emits `fn_80343140` as a forwarder to `ovr_SelectThread` from this override; this tree’s `generated/ppc_recomp.145.cpp` already does that. Context save, the switch callback, `OSSetCurrentContext`, and `OSLoadContext` stay the original calls, including the fiber switch inside `OSLoadContext`. The A100 VI-queue second `SelectThread(0)` is unchanged.

## Algorithm

Run queues are 8-byte head/tail pairs at `0x807DAED0 + rotl(priority, 3)`. The priority bitmap is one word at SDA`+0xFFFFA478`. Priority `p` in 0..31 sets bit `1<<(31-p)`. Priority 0 is the most significant bit. `cntlzw` of the bitmap is the best (smallest) priority number. A positive word at SDA`+0xFFFFA470` suspends scheduling; `SelectThread` returns 0. A value `<= 0` runs the select.

`SelectThread(arg)`:

1. If the suspend word is `> 0`, return 0.
2. If the current OSContext (`0x800000D4`) is not the current thread (`0x800000E4`), return 0.
3. If that thread is RUNNING (`state == 2`) and `arg == 0`, demote it only when its priority number is strictly greater than `cntlzw(bitmap)`. Equal priority does not preempt. `arg != 0` always demotes a RUNNING thread.
4. Demote appends the thread to `RunQueue[priority]`, sets the bitmap bit, and sets the reschedule flag.
5. If the context flag at `+0x1A2` does not have bit 1 set, call `OSSaveContext`. A non-zero return aborts the switch.
6. If the bitmap is 0, call the switch callback at SDA`+0xFFFF93B8` with `(current, 0)`, clear the current thread, install the idle context at `0x807DAFD0`, and wait until the bitmap is non-zero.
7. Otherwise unlink only the head of the best ready queue, mark it RUNNING, clear that bitmap bit if the queue is now empty, call the switch callback `(old, new)`, store the new current thread, `OSSetCurrentContext`, then `OSLoadContext`.

`SelectThread` does not walk the ready queue. It reads one head.

## What it costs

`SCR_A145_SELECT_PROF=1` (not a production run) on a2g scale 1, timer stopped before `OSLoadContext` so the other fiber’s run is not included:

| Window | Calls/frame | Early-outs | Dequeues | Exclusive ms/frame |
|---|---:|---:|---:|---:|
| ~1000 draws | ~115 | ~80 (0.044 ms) | ~35 | early 0.044 + switch 0.022 |
| ~2340 draws | ~156 | ~105 (0.054 ms) | ~51 | early 0.054 + switch 0.030 |

About 80 of the calls are guest callers, ~31 are the A144 wakeup’s own `SelectThread(0)`, and ~1–2 are the A100 VI second select. The second select is not the heavy-view gap. Idle was 0 in these windows. `OSSaveContext` ran about twice a frame at ~1000 draws and not at all in the heavy sample.

## a2g scale 1, sampler off

| Window | A144 | A145 |
|---|---:|---:|
| ~70–240 draws | (route passes through at ~60) | ~60 unique XFB/s |
| ~1000 draws | ~54–58, gap ~13–18 ms | **~59–60**, gap ~9–17 ms |
| ~2100–2500 draws, before the stall | one sample ~40 | **~30–42** (best 42), gap ~23–33 ms |

Two runs held the ~1000-draw window. The third softlocked there. Both runs that reached the heavy view then hit the usual VI/XFB softlock (unique XFB 0, VI-post skip in the millions). Those stalled samples are not counted. No `DEVICE_LOST`. `unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`.

The ~1000-draw window is at the target. The heavy view is not. `SelectThread` itself is under 0.1 ms/frame there, so the remaining ~23–33 ms is other guest code.

SIGPROF across the run (including the softlock tail) still lands in `ovr_OSWakeupThread`, `OSRestoreInterrupts` (`fn_8033FE50`), `fn_80342F40` (priority run-queue adjust), `fn_80344080`, and `fn_803EBF3C`. That is the next measurement, not another pass over `SelectThread`.

## Tests

`scr_a145_select_thread_test`: bitmap bit numbering, strict yield, same-priority FIFO, best-priority dequeue, empty-queue bit clear. Linux and Wine OK. Regression count **265**. Win Vulkan / iGPU **UNVERIFIED**.

## Reproduction

```bash
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a2g_tr1_enter.txt
# SCR_A145_SELECT_THREAD_OPT=0 restores fn_80343140
# SCR_A145_SELECT_PROF=1 logs A145-select (not a production number)
```

Evidence: `out/a145_repro/`, `out/perf_60fps_tropical/a145/`.
