# A142 — Guest-thread gap vs FIFO MMIO

## What the 55 ms is

On the guest thread (`GameThread`, not the SDL event thread), `--perf` plus
`SCR_A142_GUEST_FIFO_PROF=1` during `tools/a2g_tr1_enter.txt` at scale 1:

| Piece | Per guest step, outdoor |
|---|---:|
| Gap wall | ~41–46 ms |
| Gap CPU (`CLOCK_THREAD_CPUTIME_ID`) | ~39–44 ms |
| `GPFifo_Write8/16/32` exclusive | **~2.9–3.3 ms** |
| Typed BP enqueue | **~0.4 ms** (~4–5k calls) |
| Typed XF enqueue | **~0.08 ms** |
| `FrameLoopWait` in-wait | ~0–3 ms |
| `GX_SyncGPU` | ~0 |

FIFO writes in that window: ~23–27k `Write8`, ~7–8k `Write16`, ~36–44k `Write32`,
~180–220 KiB. The guest is not blocked: wall and CPU match. FIFO MMIO plus typed
enqueue are about **8%** of the gap. The other **~40 ms is recompiled guest code
and other host calls**, running at the same time as GX-thread `topDecode`.

Equation:

```
unique-XFB interval ≈ in-wait + gap
gap CPU ≈ recompiled game + other host calls + FIFO MMIO + typed enqueue
FIFO MMIO + typed enqueue ≈ 3.5 ms
recompiled game and other host calls ≈ gap CPU − 3.5 ms ≈ 40 ms
```

At ~17 unique XFB/s the interval is ~59 ms. That is the guest gap, not
`topDecode` (~18 ms on the other thread) and not presentation (~4–6 ms).

## Scale

| | Scale 1 a2g | Scale 3 a2g | A4A DX11 (documented, `0e33211`) |
|---|---:|---:|---:|
| Title / early unique XFB/s | ~60 | ~60 (then softlock) | ~60 |
| Outdoor unique XFB/s | **~17** | not reached (softlock at draws/xfb 193) | **~60**, scale 3, ~670 draws |
| Outdoor draws/xfb | ~870 | — | ~670 |

Scale 1 is already slower than the documented scale-3 DX11 result, so internal
scale does not explain the gap. The scale-3 outdoor run softlocked and is not
a successful measurement. DX11 was not rebuilt.

## Guest-thread samples

`SCR_A142_SAMPLE=1` uses `SIGPROF` on the game thread (the SDL thread only
`ppoll`s in `Window_RunEventLoop` and is not the guest). About 27k guest
samples in the outdoor window. Hottest resolved sites:

| Samples | Where |
|---|---|
| ~1106 | `ovr_OSWakeupThread` (`hle_os.cpp`, original wakeup) |
| ~1064 / ~1053 / ~664 | `ppc::fn_8033FE10` / `fn_8033FE50` |
| ~874 / ~652 | `ppc::fn_80343F80_impl` |
| ~445 | `ppc_mtmsr` |

No single function is most of the 40 ms. The time is spread across recompiled
PPC, with the OS wakeup/scheduler path and ordinary loads among the hotter
sites. `ld32n` appears, which is a normal guest load, not FIFO MMIO.

## What was not the regression

- Per-write FIFO entry and typed enqueue (~3.5 ms). Cutting that cannot reach 60 unique XFB/s.
- `GX_SyncGPU`, A124 fences, Present, TEV `OnBP`.
- ppcrecomp is still `-O2`, the same flag as A4A.

## Diagnostics (default off)

- `SCR_A142_GUEST_FIFO_PROF=1` with `--perf` logs `A142-guest:`.
- `SCR_A142_SAMPLE=1` with `--perf` samples the game thread.
- Neither changes FIFO ordering, wakeups, or the default runtime.

## Tests

- `scr_a142_guest_fifo_split_test`
- Linux and MinGW/Wine
- Regression count **262** (A141’s 261 + 1)
- Softlock: still intermittent (scale 3 a2g did not reach outdoor)
- Win Vulkan / iGPU: **UNVERIFIED**

## Next

Profile the recompiled OS scheduler and the hot `fn_8033FE*` / `fn_80343F80`
bodies. That ~40 ms of guest PPC is the difference versus the documented 60
unique XFB/s. Do not spend the next cycle on FIFO write micro-opts.

## Reproduction

```bash
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 \
  SCR_A142_GUEST_FIFO_PROF=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a2g_tr1_enter.txt
```

Evidence: `out/a142_repro/`.
