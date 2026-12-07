# A151 — Three VI fields per heavy Tropical Resort picture

Starting commit `b2cdafd9e7feca3ef205beb210f31862b91dcc10`
(`v0.4.0-155-gb2cdafd`). Same binary as manual play:
`./out/SonicColorsRecomp`. Config stays `internal_scale = 3`
(EFB 1920×1584), `frame_rate = 60`, `vsync = false`, Vulkan, RTX 3080.
Scale 1 in A150 was a `--scale 1` override and was not written back.
Route `tools/a5q_tr1_enter.txt`. Evidence: `out/a151_trace/`.

`SCR_A151_TRACE=1` is off unless set. It does not run in normal play.

## The cadence is exact

On a scale-3 trace run, every status window in the heavy view
(about 2200–2400 draws/XFB) counted VI fields between unique XFBs as:

| Fields between pictures | Count in one heavy window |
|---:|---:|
| 1 | 0 |
| 2 | 0 |
| 3 | ~60 |
| 4 or more | 0–2 |

A light window on the same run (about 70 draws) was almost all 1 field.
That matches the A150 staircase on the same route: under 500 draws stays
on 1 field (~60 unique XFB/s), ~1000 draws sits on 2 fields (~29.8), and
2000 or more sits on 3 fields (20.1). Guest VI stays at 60 Hz. The in-wait
is the leftover to the next field boundary after `FrameLoopWait`'s
equal-count spin has already exited (0 ms in the heavy view). Gap plus
in-wait is 50 ms, which is three fields. It is not 50 ms of one block of
work plus a separate 9 ms of useful work.

## Who runs on a VI field

`fn_803EBF3C` is the idle thread. Its body is a loop: `OSWakeupThread` on
the queue at SDA−0x5358, `PPC_CHECK_IRQ`, branch to itself. It never
returns.

When a VI field is delivered, the guest PC is inside that loop about 180
times out of 184 in a heavy window. The idle thread is what the interrupt
is taken on. That is also true in the light, 1-field windows.

Wakeups in a heavy 3-second window: about 4.6×10^8 calls. Essentially all
of them are from `fn_803EBF3C`, and essentially all of them see an empty
queue. `SelectThread` from that path is a few thousand calls, not hundreds
of millions. A light window spins at the same rate. The spin fills time
while every other guest thread is waiting. It does not decide when the
next picture is produced. A148 already runs the wakeup walk on the host.
Making this empty call cheaper does not create a VI event and does not
move the picture earlier.

## CPU that is not the idle thread

Fiber switches while the trace is on, heavy window of about 3 seconds:

| Entry | Time in the window | Switches |
|---|---:|---:|
| `803ebf3c` idle | ~2600 ms | ~1840 |
| `80607eb0` | ~11 ms | ~1040 |
| `80539604` | ~9 ms | ~70 |
| `80556028` | ~4 ms | ~1900 |
| `8063a420`, `8063a4c8`, `8063a520` | ~1 ms each | ~185 each |

`8063a4c8` is the render loop that calls `VIWaitNextRetrace`, bumps a
counter, calls `fn_80636D50`, and repeats while a flag is set. It wakes
once per VI field (~60/s), does a few microseconds, and sleeps until the
next field. The other render entries do the same. None of them accumulate
tens of milliseconds.

Non-idle guest fibers together are on the order of 10 ms per second of
wall time, about half a millisecond per heavy picture. The boot fiber's
entry is 0 and it was not in the top of the switch list. SIGPROF on the
guest thread during the gap lands in the idle wakeup path for the same
reason: that is the fiber on the core.

## GPU time

`SCR_A4M_GPU_TS=1` writes a timestamp pair around each draw/EFB command
buffer and around EFB copies and the present. Results are read on the
present fence the next frame already waits for. Enabling the timestamps
does not add a second wait. In the heavy windows:

| GPU stage | Per unique XFB |
|---|---:|
| Draw command buffers | ~5–6 ms |
| EFB copies | ~2 ms |
| Present | ~0.2 ms |

The overlay blit counter stays 0 because Vulkan does not feed
`Perf_NoteGpuNs`. These timestamp totals are the GPU times. They are not
50 ms, and they do not grow from one field to three. `GX_SyncGPU` in the
`--perf` line stays 0, so the guest is not blocked in a CPU wait for the
GX thread to drain.

A light window on the same run was about 0.4–1.7 ms of draw GPU time and
one VI field per picture.

## What actually forces the third field

The work that produces a picture (guest fibers other than idle, plus the
GPU) fits in one 16.7 ms field. The heavy picture still lands on the third
field because the guest threads that copy the XFB and step the frame are
asleep in `VIWaitNextRetrace` until a field arrives, and a new XFB is only
completed on every third wake.

Draw count tracks which step of that grid the scene sits on (one, two, or
three fields). It does not track a 50 ms chunk of guest or GPU work. At
~1000 draws the gap is ~23 ms (two fields). At ~2400 draws the gap is
~41 ms (three fields). The in-wait shrinks by the same amount so the sum
stays on the field boundary.

Skipping those waits, or shortening the idle spin, would not be a cut of
the work that builds the picture. It would change when the guest observes
the next retrace. That is left in place.

## What was added

With `SCR_A151_TRACE=1` (and `SCR_A4M_GPU_TS=1` for the GPU numbers),
`--perf` logs `A151` (fields per XFB, whether the VI interrupt landed in
the idle loop, wakeup call counts) and `A151-threads` (fiber time by
entry). Both stay off in normal play.

No default-on optimisation was added. There is no measured guest or GPU
cost on the path to the next XFB large enough to move a 50 ms picture
onto the 33 ms step without dropping a VI wait.

## Tests

`scr_a143_mtmsr_inline_test`, `scr_a144_guest_sched_test`,
`scr_a145_select_thread_test`, `scr_a147_device_lost_latch_test`,
`scr_a148_thread_priority_test`: OK. `ctest -N`: Total Tests: 0.
The trace run had no `DEVICE_LOST`. `tools/a2g_tr1_enter.txt` was not
re-run; default play does not take the trace. Native Windows and the
iGPU were not run.
