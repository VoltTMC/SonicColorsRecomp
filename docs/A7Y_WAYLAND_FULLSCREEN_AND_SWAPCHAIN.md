# A7y — Wayland fullscreen present and final-swapchain proof

## Reproduced (RTX 3080, KWin Wayland)

| Capture | Path | Observation |
|---|---|---|
| Before (A7x era) | `out/a7x_repro/desktop_right.png` | Near-black FS; only FPS overlay (`present_calls=0` then later content with A≈0 blend). |
| Startup / menu | `out/a7y_repro/startup/`, `menu/` | Splash logo on black; cinematic fills left 1920×1080; desktop≡active for menu. |
| After FS gameplay | `out/a7y_repro/after/desktop_gameplay.png` | Title scene fills left monitor; desktop mean ≈ active (~30). |
| Overlay off | `out/a7y_repro/overlay_off/` | SEGA logo FS without FPS box (TL contrast drops vs overlay-on). |
| Windowed | `out/a7y_repro/windowed2/`, `swap_win/` | Swap readback meanRGB≈230, meanA=255; letterbox `(31,0)1849×1040` on 1912×1040. |
| Swap dumps | `out/a7y_repro/swap_dump/` | Final swapchain `zeroA=0`, `meanA=255`, `compositeAlpha=0x1`; gen 1→2 rebuild logged. |

KWin/SDL: `live_sdl_windows=1`, `driver=wayland`, FS `1920×1080`, windowed `1912×1040`, `format=44`, `compositeAlpha=0x1`.

The “640×480 second window” is **not** a second top-level surface: it is the opaque ImGui FPS panel on frames where game RGB is black/transparent to the compositor, and/or guest splash art. Pixel edge scans show no hard 640×480 luminance break once alpha is opaque.

## Root causes addressed

1. **Opaque-alpha image views stale after swapchain recreate**  
   A7x built FBs once; same-size SUBOPTIMAL recreate left views on destroyed images → A stayed 0 → black FS + overlay inset.  
   **Fix:** `Vk_SwapchainGeneration()`; rebuild when gen changes (logged gen=1→2 on FS).

2. **Swapchain sync only on resize flag**  
   NVIDIA+KWin often SUCCESS with stale extent after settle.  
   **Fix:** every acquire compares `Scr_ChooseSwapchainExtent(WSI, client)` to live extent.

3. **Fullscreen settle too eager**  
   **Fix:** wait for desktop-mode pixel size / growth off pre-FS size; `SDL_SetWindowOpacity(1)`.

4. **No final-swapchain RGBA proof**  
   **Fix:** `SCR_A7Y_SWAP_DUMP` (+ `TRANSFER_SRC`) readback before claiming compositor correctness.

## Still open

- **A5q** outdoor visual sign-off (independent).
- Native Windows GPU eyeball of opaque-alpha + generation path.
