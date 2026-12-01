# A7w — Window ownership and Vulkan presentation

## Ownership

| Phase | Window | Present path |
|---|---|---|
| Launcher | SDL window **without** `SDL_WINDOW_VULKAN` | `SDL_Renderer` + ImGui SDLRenderer3 |
| Handoff | Hide → destroy renderer → destroy window; poll until `SDL_GetWindows` is empty | — |
| Game | New SDL window **with** `SDL_WINDOW_VULKAN` | `GX → NativeRender → Vulkan → swapchain` |

Exactly one visible game window must remain after Play. The launcher must not leave a mapped sibling surface.

## Fullscreen / resize → swapchain

Pre-A7v D3D11 `Video_Present` called `Window_TakeResized()` every frame and `ResizeBuffers`. The Vulkan path only recreated on `OUT_OF_DATE` / `SUBOPTIMAL`, which NVIDIA Wayland often does **not** return when the drawable changes.

A7w restores the poll:

1. `Window_Create` (Linux): after `SDL_SetWindowFullscreen`, pump events until the drawable settles; set `s_resized` so the first present can re-sync.
2. `Vk_SyncSwapchainToWindow`: if `Window_TakeResized()` and client size ≠ current extent → `Vk_RecreateSwapchain`.
3. `Vk_AcquireImage` calls sync before acquire.
4. `Scr_ChooseSwapchainExtent` (`runtime/gx/swapchain_extent.h`): honour WSI `currentExtent` when set; for `(0,0)` / `UINT32_MAX` use `Window_ClientSize`.

## Present letterbox

XFB blit destination uses `Present_ComputeLetterbox(swapchainExtent, widescreen, integerScale)`. A stale swapchain (e.g. windowed size under a fullscreen shell, or a tiny extent) appears as a small top-left image on a black fullscreen surface — the “second 640×480 surface” failure mode when the extent collapses to XFB size.

## Tests

| Target | Covers |
|---|---|
| `scr_a7w_swapchain_extent_test` | Extent pick + letterbox geometry |
| `scr_a7w_fullscreen_resize_test` | TakeResized → recreate contract |
| `scr_a7w_launcher_game_handoff_test` | SDL launcher destroy leaves 0 windows |
| `scr_a7w_single_game_window_test` | One visible Vulkan-flagged game window |
| `scr_a7w_render_target_attachment_test` | Colour/depth attachment identity |
| `scr_a7w_vulkan_frame_presentation_test` | Clear→draw→present ordering |

## A5q

Outdoor visual sign-off remains **open** unless independently verified.
