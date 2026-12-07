# A143 — Recompiled PPC: inline `mtmsr`

## Hot functions

| Host symbol | Guest | What it is |
|---|---|---|
| `ppc::fn_8033FE10` | `0x8033FE10` | `OSDisableInterrupts`. Clears MSR[EE], returns the old bit. |
| `ppc::fn_8033FE50` | `0x8033FE50` | `OSRestoreInterrupts`. Sets or clears MSR[EE] from r3. |
| `ppc_mtmsr` | `mtmsr` | Host helper both of those call, and every real `mtmsr`. |
| `ppc::fn_80343F80_impl` | `0x80343F80` | `OSWakeupThread`. Disables interrupts, walks the queue, marks threads ready, calls `SelectThread` (`fn_80343140`) if the run queue changed, restores interrupts. |
| `ovr_OSWakeupThread` | same | Host wrapper: runs the original, then `SelectThread(0)` when the queue is the VI wait queue (A100). |

`OSDisableInterrupts` never needs an interrupt check: it only clears EE. `OSRestoreInterrupts` and a real `mtmsr` need `ppc_check_irq` only when EE goes from off to on and an interrupt is already pending or was deferred while EE was off.

A142 samples hit these because every critical section is a call into `ppc_mtmsr`, not because one of them is a long loop. `OSWakeupThread` itself is real guest scheduler work (queue walk + `SelectThread`).

## Change (always on)

`ppc_mtmsr` is now `always_inline` in `ppc_context.h`. The body is the same:

- store the new MSR
- if EE rises and (`g_ppcIrqPending` or `g_irqDeferred`), clear the deferred flag and call `ppc_check_irq`

Clearing EE does not call `ppc_check_irq`. There is no switch: the inline is the only implementation.

## a2g scale 1 (uninstrumented, `--perf`)

A142 outdoor at ~860 draws/XFB: unique XFB/s **~17**, gap **~55 ms**.

A143 run 1, same script:

| Window | draws/XFB | unique XFB/s | gap |
|---|---:|---:|---:|
| ~859 | 859 | **59.7** | 8.7 ms |
| ~1000 | 1000 | **50–56** | 14–20 ms |
| ~1234 | 1234 | **59.7** | 10.6 ms |
| ~2400 | 2340–2460 | **27–35** | 28–36 ms |

A142 on that heavy ~2400-draw window was about **12–16** unique XFB/s with an ~80 ms gap. The run then hit the known VI/XFB softlock; the tail is not counted. A second a2g start softlocked on the title (`draws/xfb` 70) and is discarded.

Scale 3 outdoor was not completed (A142 scale-3 run softlocked before outdoor). A4A DX11 ~60 at scale 3 stays a documented figure (`0e33211`), not a fresh measurement.

Guest VI stayed ~60 Hz. `GX_SyncGPU` stayed ~0. Present stayed ~4–6 ms.

## Tests

- `scr_a143_mtmsr_inline_test`: disable never delivers; enable delivers only with a pending or deferred interrupt.
- Linux and MinGW/Wine OK.
- Regression count **263** (A142’s 262 + 1).
- `DEVICE_LOST`: none on these runs.
- Softlock: still intermittent.
- Win Vulkan / iGPU: **UNVERIFIED**.

## Next

Heavy outdoor (~2400 draws) is still ~28–35 unique XFB/s with a ~30 ms guest gap. That remaining time is broader recompiled PPC, including `OSWakeupThread`’s queue walk and `SelectThread`, not `mtmsr` call overhead.

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
tools/run_nvidia_clean.sh env SCR_VK_DEVICE=3080 SCR_A7Z_NO_OVERLAY=1 \
  ./out/SonicColorsRecomp --skip-launcher --scale 1 --no-vsync --perf \
  --nand out/test_nand --mute --renderer vulkan \
  --input-script tools/a2g_tr1_enter.txt
```

Evidence: `out/a143_repro/`.
