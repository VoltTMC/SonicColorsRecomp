# A152 — Render VIWait burst (rejected for throughput)

Starting from the A151 tip. Same binary: `./out/SonicColorsRecomp`.
Config `internal_scale = 3`, `frame_rate = 60`, `vsync = false`, Vulkan,
RTX 3080. Route `tools/a5q_tr1_enter.txt`. Evidence: `out/a152_viwait/`,
`out/a152_burst/` (`s3_burst`, `s3_cb`, `s3_soft`, `s3_phase`, `s3_nosleep`,
`s3_synth`).

`SCR_A151_TRACE=1` logs `A152-viwait` / `A152-sleep` LR histograms (default
off). `SCR_A152_RENDER_VI_BURST` defaults **off**.

## What the LR traces show

Heavy windows (~2300–2500 draws/XFB, unique XFB/s ≈ 20, fields/XFB = 3):

| Caller LR | Role | Heavy window |
|---|---|---|
| `8063a4e8` | `fn_8063A4C8` render `VIWaitNextRetrace` | ~2 waits/XFB, nearly all gap time |
| `8063a450` | `fn_8063A420` render VIWait | ~3 waits/XFB, ~0 cost |
| `800127d0` | `FrameLoopWait` VIWait | 1/XFB, in-wait only |
| `803414e0` | mutex / cond sleep (`fn_80341430`) | dominant non-VI gap sleeper |
| `80369fac` | `GXDrawDone` PE wait | ~2/XFB, ~1 ms |

Light windows stay on 1 field (~60 unique XFB/s). Guest VI stays 60 Hz when
burst is off. GPU draw+EFB remains ~8 ms/XFB. `Perf_WaitFields()` is already 1
at `frame_rate=60`; the three-field picture interval is not FrameLoopWait’s
integer wait.

## What was tried

1. **Tight / phase burst** — extra immediate returns per real host field for
   render LRs when last XFB had ≥800 draws, with `SelectThread` between slices.
   Enters rose; unique XFB/s stayed **~20**; fields/XFB hist stayed **3**.
2. **Callbacks only** — run VI pre/post callbacks on skip. No throughput win.
3. **Soft `g_viFieldCount`** — `guest_vi_hz` ~360; unique XFB/s stayed **~20**.
4. **Always-skip dense render VIWait** — softlock at first ≥800-draw window
   (`A100-stall` xfb=1122, hints A+C).
5. **XFB-progress budget (2 synthetic + 1 real)** plus **synthetic retrace**
   (bump SDA−0xA6AC, callbacks, wake VI queue at SDA−22904; never move SDA
   backwards on host `OnEvent`). No softlock; heavy unique XFB/s still **~20**,
   hist still **3**.

So the heavy picture is not gated on the software retrace counter alone, and
extra render `VIWait` returns (with or without ISR callbacks / SDA bumps / VI
queue wakes) do not collapse the three real 16.7 ms steps.

## Left in the tree

- A152 LR histograms under `SCR_A151_TRACE=1`.
- `OSSleepThread` `Originals[]` hook (needed for A152-sleep).
- Opt-in `SCR_A152_RENDER_VI_BURST=1` for further experiments only.

## Next lead

Main spends the gap in `fn_80341430` (mutex/cond at `803414e0`), not in
VIWait. Soft VI count changes do not unblock that path. The signal that ends
those waits still lines up with **real** host VI `OnEvent` periods. Collapsing
the cadence likely needs that handshake to complete inside one host field
(without claiming 60 via wait skip / idle shorten / XFB duplicate).

## Tests

`scr_a152_render_vi_burst_test`, A143–A148: OK. No `DEVICE_LOST` on the
matched runs.
