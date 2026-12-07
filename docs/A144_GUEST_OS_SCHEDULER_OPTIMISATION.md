# A144 — Host walk for `OSWakeupThread`

## Scheduler

| Symbol | Guest | Behaviour |
|---|---|---|
| `fn_80343F80` | `0x80343F80` | `OSWakeupThread` |
| `fn_80343140` | `0x80343140` | `SelectThread` |
| `fn_8033FE10` / `fn_8033FE50` | `0x8033FE10` / `0x8033FE50` | disable / restore interrupts (A143 inline `mtmsr`) |

`OSWakeupThread` (interrupts off):

1. While `queue->head` is set, unlink it (`head = next`, `next->prev = 0`, or `tail = 0` if it was last).
2. Set the thread state halfword at `+0x2C8` to 1 (READY).
3. If the word at `+0x2CC` is negative, leave it off the run queue.
4. Otherwise append it to `RunQueue[priority]` at `0x807DAED0 + priority*8`, set the priority bitmap at SDA`−0x5B88`, and set the reschedule flag at SDA`−0x5B8C`.
5. If that flag is set, call `SelectThread(0)`, then `OSRestoreInterrupts`.

`SelectThread(0)` yields the current RUNNING thread only when its priority number is strictly better (smaller) than the best ready priority (`cntlzw` of the bitmap). Otherwise it returns without a switch. `OSWakeupThread` already makes that call when it readied anyone.

## A100 wrapper

`ovr_OSWakeupThread` still calls `SelectThread(0)` again when the queue is the VI wait queue (SDA`−22904`). A100 needed that so a READY VI waiter (prio 14, `VIWaitNextRetrace`) is not left behind. The second call is unchanged.

## Change (default on)

`SCR_A144_GUEST_SCHED_OPT` (default on, `=0` uses `fn_80343F80`) performs steps 1–4 in `GuestOs_WakeupQueue`, then the same `SelectThread(0)` / `OSRestoreInterrupts` / VI second select.

Invariant: queue links, READY state, suspend skip, run-queue slot, priority bit and reschedule flag match `fn_80343F80`. `SelectThread` itself is still the recompiled function.

## a2g scale 1 (uninstrumented)

| Window | A143 | A144 |
|---|---:|---:|
| ~1000 draws/XFB | ~50–56 unique XFB/s, gap ~14–20 ms | **~54–58**, gap ~13–18 ms |
| ~2400 draws/XFB | ~27–35, gap ~28–36 ms | **~40** on one sample, then the run softlocked |
| ~860 draws/XFB | ~60 | not a separate sample in this run (passed through ~1000) |

The host walk does not by itself hold heavy views at 60. `SelectThread` is still recompiled PPC and still runs on every reschedule, plus the A100 second call on the VI queue.

A second start that softlocks on the title is not counted. No `DEVICE_LOST`.

## Tests

- `scr_a144_guest_sched_test`: two-thread queue, suspend skip, bitmap, sticky reschedule flag.
- Linux and MinGW/Wine OK.
- Regression count **264** (A143’s 263 + 1).
- Win Vulkan / iGPU: **UNVERIFIED**.

## Next

`SelectThread` (`0x80343140`): priority bitmap, yield, and the context-switch callback. That remains on the heavy-view guest gap.

## Reproduction

```bash
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a2g_tr1_enter.txt
# SCR_A144_GUEST_SCHED_OPT=0 restores fn_80343F80
```

Evidence: `out/a144_repro/`.
