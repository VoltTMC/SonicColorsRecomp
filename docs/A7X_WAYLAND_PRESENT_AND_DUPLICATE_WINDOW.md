# A7x — Wayland present opacity and the “duplicate 640×480 window”

## Reproduced symptoms (RTX 3080, KWin Wayland)

| Capture | Path | Observation |
|---|---|---|
| Before | `out/a7x_repro/midgame_desktop.png`, `fs_title/desktop.png` | Fullscreen game monitor nearly black (mean ≈1–4); only FPS overlay bright → looks like a second 640×480 window |
| Before | ActiveWindow / EFB BMPs | Same frames have normal RGB content (mean ≈17–34 / safety ≈245) |
| After | `out/a7x_repro/after/desktop_right.png`, `launcher_after/` | Desktop mean matches ActiveWindow; no 640×480 luminance boundary; `live_sdl_windows=1` |

KWin scripting listed **one** `SonicColorsRecomp` top-level window at 1920×1080. The “second window” is **not** a second SDL/KWin surface.

## Root causes

1. **Dark / “missing” fullscreen (Wayland)**  
   XFB present used `vkCmdBlitImage` from the EFB. Guest EFB alpha is frequently **0**. Swapchain clear also used a zero-initialised `VkClearColorValue` (a=0). Even with `VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR` requested, the Wayland/NVIDIA path composited those pixels as transparent → desktop shows black; ImGui overlay (opaque) remains → inset illusion.  
   Client-buffer captures (ActiveWindow, EFB dumps) still showed correct RGB, which is why A7w’s EFB screenshots looked fine.

2. **“640×480 window”**  
   The opaque ImGui FPS overlay on an otherwise black fullscreen shell. Not a second top-level window; launcher handoff already destroyed the SDL launcher (`launcher handoff: no leftover SDL windows`).

3. **Why A7w verification missed this**  
   A7w checked swapchain extent (1920×1080), letterbox fill, EFB BMPs, and SDL window counts — none of which observe compositor blending of alpha=0 swapchain pixels on Wayland.

## Fixes

- Prefer `VK_FORMAT_B8G8R8A8_UNORM` + sRGB nonlinear (match EFB / X11).
- Select `compositeAlpha` from `supportedCompositeAlpha` (prefer OPAQUE).
- Letterbox clear with **a=1**.
- After XFB blit: **opaque-alpha pass** (colour write mask = A only, write 1.0) so RGB from the blit is preserved and alpha is forced opaque.
- Wire `Perf_OnPresentBegin/End` + `Perf_NoteXfbDraws` into `VkGx_PresentXfb` (overlay `present_calls` / `draws/xfb` were stuck at 0).

## Tests

`scr_a7x_duplicate_top_level_window_test`, `scr_a7x_launcher_handoff_visibility_test`, `scr_a7x_vulkan_surface_window_ownership_test`, `scr_a7x_fullscreen_render_submission_test`, `scr_a7x_pipeline_state_completeness_test`, `scr_a7x_render_target_content_test`, `scr_a7x_efb_xfb_content_preservation_test`, `scr_a7x_colour_space_output_test`.

## Still open

- **A5q** outdoor visual sign-off (character colour / HUD) — independent of this present-alpha defect.
- Native Windows GPU verification of the opaque-alpha pass not run in this session.
