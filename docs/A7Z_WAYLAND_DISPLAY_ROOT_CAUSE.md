# A7z — Root cause of the still-visible Wayland “black + 640×480” display

## Acceptance status

**Not claiming visual acceptance.** Dark/black fullscreen frames and an overlay-dominated top-left still appear on the RTX 3080/KWin desktop whenever the guest XFB is near-black. A7z proves those frames are **correctly presented** guest content, not a failed compositor blit or a second top-level window.

## Hardware / outputs

| Output | Geometry | Mode | Scale |
|---|---|---|---|
| DP-1 (priority 1) | 0,0 1920×1080 | 120 Hz | 1 |
| DP-2 (priority 2) | 1920,0 1920×1080 | ~120 Hz | 1 |

Game fullscreen lands on DP-1 (left). Captures: `out/a7z_repro/`.

## Experiments (compositor captures)

| Mode | Result |
|---|---|
| `SCR_A7Z_DIAG=solid` | Entire left monitor magenta `[255,0,255]` — KWin shows full swapchain |
| `SCR_A7Z_DIAG=markers` | Red/green/blue/yellow at **screen** corners + centre cyan |
| `SCR_A7Z_DIAG=guest_stamp` | Content **only** in TL 640×480; rest pure black (failure shape) |
| Normal play `desktop_t20` | Black + FPS overlay; **desktop ≡ swap_141** (abs diff ≈0.27) |
| Normal play `desktop_t35` | Title fills monitor; no hard edge at x=640 |

## Where the image becomes “wrong”

```
Guest EFB/XFB (often near-black splash / transition)
        ↓ letterbox blit to 1920×1080 (correct)
Final swapchain (meanA=255, RGB matches guest)
        ↓ vkQueuePresent
KWin desktop (matches swapchain)
```

First mismatch vs “expected colourful gameplay” is **guest XFB contents**, not Wayland presentation.

## Root causes (revised)

1. **Black fullscreen shell** — Presented RGB is black/near-black (guest). Alpha is opaque (`meanA=255`). Solid/markers prove the surface is updated.
2. **“640×480 second screen”** — Not a second SDL/KWin window; not an unscaled present in the normal path. It is the ImGui FPS panel on dark frames, and/or sparse guest pixels that remain in the top-left after upscale. `guest_stamp` deliberately creates a hard TL stamp; normal letterbox does not (`edge@640≈1`).
3. **Why A7x/A7y looked “fixed” then failed users** — They fixed real alpha/recreate bugs and measured opaque swapchains / bright frames, then over-claimed compositor success. Dark guest frames still look identical to the old “black + overlay inset” symptom.

## Code changes in A7z

- `SCR_A7Z_DIAG=solid|markers|guest_stamp` present diagnostics
- `SCR_A7Z_NO_OVERLAY=1` isolates game present
- ImGui `DisplayFramebufferScale = (1,1)` when `DisplaySize` is swapchain pixels

## Still open

- Guest GX/EFB quality on dark/incomplete scenes (**A5q** and related)
- Watchdog “no new frames” can freeze a bad last frame during auto-play
- Native Windows GPU verification
