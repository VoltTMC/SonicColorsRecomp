# A5q — Visual regression results

## Harness

`tools/a5q_vulkan_visual_regression.sh unopt|d3d11|compare|switches`

- **unopt / vulkan:** `SCR_VK_SHOT_PREFIX=out/a5q_vk_shot` → `out/a5q_<tag>/`
- **d3d11:** CWD `shot_%04u.bmp` (Vulkan-only prefix ignored); collect 640×480 shots newer than run mark → `out/a5q_d3d11/`
- **compare:** match by shot **ordinal**, top-down BMP orientation; MAE is advisory when XFB rates diverge

Unit test: `scr_a5q_vulkan_render_state_test` (texture identity / hash miss / sticky invalidate / XF gen model).

## Captures (2026-11-29, stacked on A5p `6a03f73`)

| Run | Renderer | Config | Shots | Notes |
|---|---|---|---|---|
| `out/a5q_unopt` | Vulkan | all A5F–A5P forced 0 | 50 @ 640×480 | timeout 150s; title~47 XFB/s; TR1~7–8; no DEVICE_LOST |
| `out/a5q_d3d11` | D3D11 | `SCR_SHOTS_FULL=1` | 252 full-res (13 overlap ordinals with unopt) | ~60 unique XFB/s — **state diverges from VK at same ordinal** |

### Scene notes (Vulkan unopt, post content-hash)

| Scene | Ordinal (approx) | Observation |
|---|---|---|
| World map | 60–66 | Geometry + HUD present; looks broadly intact |
| Area map transition | 83→84 | Large temporal delta = fade/scene change, not flicker |
| TR1 outdoor | 96–108 | **Residual defects:** character shading/texture wrong; grass/alpha noise; HUD chromatic fringing on some frames |

### Cross-renderer MAE (same ordinal — **not** same game state)

Early overlap ordinals 60–66: MAE ~70–82 (D3D still loading / different UI timing). Later 67–72: MAE >200 (fully desynced). **Do not treat as parity failure by itself.**

### Temporal Vulkan (title/world-map band)

Consecutive meanAbsRGB ≈ 4–7 on slow-changing frames — no hard alternation signature in that band after content-hash.

## Feature isolation matrix

| Feature | Unopt | Enabled | Correctness result |
|---|---|---|---|
| A5F–A5P | forced 0 | pending | Unopt baseline already has residual TR1 defects |
| A4L sync EFB | 0 (inline) | pending | not yet isolated |
| Texture content-hash | **always on (A5q)** | n/a | required; see texture doc |
| Tex retire after all frame fences | **always on (A5q)** | n/a | lifetime race fix |

## Counters (unopt, post-fix, frames≈2701)

`texUp=501 texCacheHit/hashMiss=696231/146` — content-hash reuploads fire when guest RAM changes; validated reuse dominates after warm-up. No DEVICE_LOST in the bounded run.

## Sign-off

**Not complete.** Texture content-hash + retire-ordering fixes are in; TR1 outdoor still fails visual acceptance vs D3D11. Need scene-marker-aligned captures and further XF/EFB/TEV isolation before claiming A5q done.
