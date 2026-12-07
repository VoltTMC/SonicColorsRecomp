# A150 — Scale-3 Tropical Resort picture interval

Starting commit `d5b14a867ccb2ead43c74710dcfd03bce179d06e` (`v0.4.0-154-gd5b14a8`).
Same binary for the launcher and the benches: `./out/SonicColorsRecomp`,
built with `cmake --preset linux-clang`. Manual play is
`./out/SonicColorsRecomp --data game/SNCP8P`. `out/config.ini` keeps
`internal_scale = 3` (EFB 1920×1584), `frame_rate = 60`, `vsync = false`,
Vulkan, RTX 3080. Scale 1 was `--scale 1` for that run only. Fullscreen was
turned off for the timed runs and restored to `true`.

Route: `tools/a5q_tr1_enter.txt`, 200 s, `tools/run_nvidia_clean.sh` with
`SCR_VK_DEVICE=3080`, `--no-vsync --perf --nand out/test_nand --mute`.
Three runs at each scale. Logs: `out/a150_scale3_perf/`. `tools/a2g_tr1_enter.txt`
was not repeated. No `DEVICE_LOST`.

## What the 50 ms is

Heavy windows are status lines with at least 2000 draws/XFB. Unique XFB/s is
20.1 in every run. `1000/20.1 ≈ 49.8 ms`, which is three 60 Hz VI fields
(16.67×3 = 50 ms).

| Run | EFB | Unique XFB/s | In-wait ms | VI equal-count spin ms | Gap ms | Gap is guest CPU | Present ms | Draws/XFB |
|---|---|---:|---:|---:|---:|---|---:|---:|
| s3 r1 | 1920×1584 | 20.1 | 8.81 | 0.00 | 41.40 | yes | 7.79 | 2388 |
| s3 r2 | 1920×1584 | 20.1 | 8.95 | 0.00 | 41.11 | yes | 7.95 | 2387 |
| s3 r3 | 1920×1584 | 20.1 | 8.65 | 0.00 | 41.44 | yes | 7.88 | 2353 |
| s1 r1 | 640×528 | 20.1 | 12.08 | 0.00 | 37.97 | yes | 4.54 | 2387 |
| s1 r2 | 640×528 | 20.1 | 12.00 | 0.00 | 37.77 | yes | 4.69 | 2399 |
| s1 r3 | 640×528 | 20.1 | 11.98 | 0.00 | 37.96 | yes | 4.46 | 2392 |

Medians: scale 3 is gap 41.3 ms + in-wait 8.8 ms. Scale 1 is gap 37.9 ms +
in-wait 12.0 ms. Both sums are 50 ms. The in-wait shrinks when the gap grows.
It is the time left until the third VI field, not a separate pile of work.

`VIGetRetraceCount`'s equal-count spin is 0.00 ms in every heavy window. The
field counter has already moved during the gap, so that loop does not spin.
The remaining in-wait (`otherInWait` on the `--perf` line) is the rest of
`FrameLoopWait` (`fn_800126EC`): the post-spin `VIFlushAndWait` /
`VIWaitNextRetrace` path and the bookkeeping around it. Guest VI stays 60 Hz.
Lighter parts of the same runs sit on the earlier steps of the same grid
(`s3_r1` / `s1_r1`):

| Draws/XFB | Unique XFB/s | VI fields |
|---:|---:|---|
| 0–499 | 60 | 1 (16.7 ms) |
| ~1000 | 29.8 | 2 (33.3 ms) |
| ≥2000 | 20.1 | 3 (50 ms) |

## Guest CPU in the gap

`--perf` already splits `FrameLoopWait` (in-wait) from the time until the next
call (gap). On the heavy windows gap CPU matches gap wall, so the guest thread
is running, not blocked in the kernel.

`SCR_A142_SAMPLE=1` now also keeps samples that fall in that gap
(`gap-top` in `/tmp/a142_samples.txt`). The heavy-tail delta on the scale-3
profile (8209 samples) is:

| Share of gap samples | Where |
|---:|---|
| 34.9% | `RestoreEe` (EE bit restore after a native wakeup) |
| 34.6% | `ovr_OSWakeupThread` |
| 9.8% | `fn_803EBF3C` (idle thread: wakeup, then branch to itself) |
| 5.0% | `ppc_mtmsr` |
| 4.5% | `SdaOk` |
| 3.9% | `EeBit` |
| 1.3% | `DisableEe` |

The top of the list is the idle thread's `OSWakeupThread` spin and the
interrupt bracket around it. About 4% of the delta is outside that top.
Call counts are not collected (`BKR_CALL_COUNTS` is off). The sampler is
5 ms `ITIMER_PROF`, so a function's share is a sample frequency, not a
cycle-accurate exclusive time. Title-screen idle is not this delta: it is
the last part of the run, after draws/XFB are already ~2300.

A148 already moved this wakeup path onto the host. Speeding the idle spin
does not create a new VI tick. It also cannot pull a 41 ms gap under the
33.3 ms line that would step the frame from three VI fields to two.

## Scale and the GPU

Nine times the EFB pixels does not show up as nine times the frame.
Scale 3 adds about 3 ms to the guest gap and about 3 ms to present CPU
(4.5 ms → 7.9 ms). Both scales stay on the 50 ms step.

The overlay's "GPU blit 0" is `Perf_GpuMsSmooth`. Vulkan does not call
`Perf_NoteGpuNs`, so that counter stays 0 whether or not the GPU is busy.
Draw-pass GPU timestamps were not logged on these runs. EFB-copy and present
timestamps exist behind `SCR_A4M_GPU_TS` and are resolved on the present
fence the next frame already waits for. Enabling them no longer forces a
second wait at the end of present (`SCR_A135` stays in effect). Unresolved
queries are kept instead of dropped.

## What was not changed

No guest scheduling, VI period, draw count, or EFB size change. A143–A148
stay default-on. There is no measured cut that gets the heavy gap from
~41 ms to under 33.3 ms without skipping the idle wait or the VI field the
frame is aligned to. Unique XFB/s in this view stays ~20 at 1920×1584.

`--perf` now logs `A150-wait: inWaitMs viSpinMs otherInWaitMs gapWallMs gapCpuMs`.
`SCR_A142_SAMPLE=1` also records other-thread samples and gap-only samples.

## Tests

`scr_a143_mtmsr_inline_test`, `scr_a144_guest_sched_test`,
`scr_a145_select_thread_test`, `scr_a147_device_lost_latch_test`,
`scr_a148_thread_priority_test`: OK. `ctest -N` in `build/linux-clang`:
Total Tests: 0. Native Windows Vulkan and the iGPU were not run.
A full play from the launcher was not repeated; the timed route is
`a5q` with `--skip-launcher`.
