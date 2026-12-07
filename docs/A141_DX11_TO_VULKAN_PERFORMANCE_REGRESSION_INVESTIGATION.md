# A141 — DX11-to-Vulkan performance regression

## Historical DX11 reference

Documented in `docs/A4A_PERFORMANCE_INVESTIGATION.md` (commit `0e33211`, 2026-11-23),
same machine class (RTX 3080, 120 Hz, VSync off):

| Scene | unique_xfb | draws/xfb | Flush CPU |
|---|---:|---:|---:|
| TR1, scale 3, script `tools/a2g_tr1_enter.txt` | **~60** | ~670 | ~2.1 ms |
| Title | ~60 | ~70 | — |

D3D11 was removed in `280653f` (A7v). That revision was **not rebuilt** in A141
(isolated historical build not completed). The A4A numbers are the DX11 baseline.
Current runs use `--scale 1` (fewer pixels than A4A scale 3).

## Where the 60 ms goes

`--perf` splits each guest step (`FrameLoopWait`):

| Piece | Heavy outdoor (`a5q`, ~2400 draws) | A4A-like route (`a2g`, ~870 draws) |
|---|---:|---:|
| in-wait (inside `FrameLoopWait`) | ~0.01 ms | ~2.5 ms |
| **gap** (rest of the guest loop) | **~80–90 ms** | **~55 ms** |
| `GX_SyncGPU` | ~0.00–0.02 ms | ~0 |
| unique XFB/s | ~11–12 | **~17** |

Guest VI stays ~60 Hz (timer). Unique XFBs track `simulation_hz`, not VI.

`topDecode` ~18 ms/XFB is GX-thread time **inside** `RunCommands`. It overlaps
the guest gap. It does not add to the 60 ms. Both the guest thread and the GX
thread sit near **100% CPU** on a heavy frame; `GX-sync` is not the wait.

Timing equation for one unique XFB:

```
interval ≈ in-wait + gap ≈ 0 + 55..90 ms
topDecode (≤ ~18 ms) runs on the GX thread during that gap
```

The missing ~42 ms versus `topDecode` is the **guest-thread gap**, not an
uninstrumented Vulkan present or fence wait (present ~4–6 ms, A124 draw-flush
~1 ms, both inside or beside a much larger guest loop).

## What was compared

| | A4A DX11 (documented) | Vulkan before this change | Vulkan after FIFO coalesce |
|---|---:|---:|---:|
| `a2g` unique XFB/s | ~60 | — | **~17** (868 draws/xfb) |
| `a5q` heavy unique XFB/s | n/a | ~16.5 (prof on) | **~11–12** (prof off, ~2400 draws) |
| GX-sync | ~0 (A4A) | ~0 | ~0 |

Same route and similar draw count (`a2g`, ~870 draws) is **not** 60 unique
XFB/s on current Vulkan. That is a real regression versus the A4A DX11 note,
and it is **not** explained by `topDecode`, Present, or the A124 fence.

## Changes (default on)

1. **Watermark-sized FIFO decode.** `ProcessFifoAndTyped` no longer calls
   `RunCommands` once per opcode when a typed BP/XF command is queued. The
   byte limit already stops at the typed watermark; one call decodes that
   span. A command that straddles the watermark still uses the single-case
   fallback.
2. **Coalesced GX wake.** `PlatformEvent::Set` takes a mutex. Publish/wake
   ran on every 32-byte gather and every typed enqueue. Wake only when
   `s_gpuSleeping` is set (acquire). The GX thread stores that flag **before**
   it re-checks `ringW` / typed-ready, so a publish cannot be lost.

Neither change moved unique XFB/s on the heavy outdoor route. The guest gap
remains ~55–90 ms with `GX-sync ≈ 0`.

### Correctness

- Typed commands still apply at their FIFO watermarks.
- Required Flushes, A124–A140 behaviour, and BP/XF ordering are unchanged.
- Wake protocol covered by `scr_a141_fifo_wake_coalesce_test`.

## Tests

- Linux: `scr_a141_fifo_wake_coalesce_test` OK
- MinGW + Wine: same test OK
- Regression count: **261** (A140’s 260 + 1)
- DEVICE_LOST: none on these runs
- Softlock: still intermittent (seen on a prof-off run that never reached outdoor)
- Win Vulkan / iGPU: **UNVERIFIED**

## Next

The limiter is **guest-thread time outside `FrameLoopWait`** (~55 ms at ~870
draws/xfb, ~80–90 ms at ~2400). Next step is to split that gap (recompiled
game vs MMIO `GPFifo_Write*` / typed enqueue) on the `a2g` route and cut the
part the DX11 path did not pay. Do not spend the next cycle on Present, TEV,
or `topDecode` sub-stages.

## Reproduction

```bash
# Guest gap (the 60 ms answer). Profiling counters off.
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a2g_tr1_enter.txt
```

Evidence: `out/a141_repro/` (`perf_r1`, `noprof`, `after_noprof`, `wake_r1`, `a2g`).
