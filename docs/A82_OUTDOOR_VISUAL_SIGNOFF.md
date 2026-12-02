# A82 — Outdoor Visual Validation and A5q Sign-Off

## Status

**A5q outdoor visual sign-off: CLOSED** (RTX 3080, CachyOS, 2026-12-02).

Baseline: A81 `2fb9d93` (EFB-copy sticky invalidation). Tip of this milestone is pushed to `origin/main`.

## Route

| Item | Value |
|------|--------|
| Script | `tools/a5q_tr1_enter.txt` (XFB-paced) |
| NAND | `out/test_nand` |
| Stage gate | `stg110` Tropical Resort Act 1 |
| Renderer | Vulkan only |
| Opts | A5l–A5p **default-on**; A81 `InvalidateStickyDesc` after EFB-copy active |
| Device | `SCR_VK_DEVICE=3080` (NVIDIA GeForce RTX 3080) |
| Shots | `--shots 30 --shots-start 2400`, `SCR_VK_SHOT_PREFIX=…/efb` |

### Primary pass (no overlay)

- Log: `out/a82_visual_signoff/logs/primary_no_overlay.log`
- Env: `SCR_A7Z_NO_OVERLAY=1` (stable long outdoor; overlay confirmed separately)
- Outdoor: **≈161 s**, **322** `stg110` EFB frames (`xfb_since_stage` 27…9657)
- EFB copies in-session: tens of thousands (A81 path continuously exercised)
- `unsup=0`, `a7tAttMiss=0`, no device-lost

### Overlay pass

- Log: `out/a82_visual_signoff/logs/overlay_pass.log`
- `overlay=ok` on RTX 3080; A5l–A5p on
- Outdoor: **≈32 s**, **65** frames; **late_rect 0/59**
- Performance overlay does not disturb EFB game content (EFB is pre-overlay guest buffer; present path recorded overlay ready)

## A81 regression on full route

| Check | Result |
|-------|--------|
| A81 black rect metric (`best_run≥80×40` centre) on late outdoor | **0 / 316** |
| Overlay-pass late rect | **0 / 59** |
| Matched former footprint (~250,288 104×98) | non-black throughout sampled reps |

## Visual inspection (representative)

Captured under `out/a82_visual_signoff/crops/` and indexed in `INDEX.json` / `INDEX.md`.

| outdoor_sec | Scene | Notes |
|-------------|--------|--------|
| 0.5–3.5 | Initial outdoor / ACT 1 card | Full Sonic; HUD intentional cyan rules |
| ~8–25 | Standing / walking near pool | Water transparency, drop shadow, boost HUD |
| ~40–70 | Motion (spin / homing aura) | Blue spin sphere blends; no black patches |
| ~90–110 | Behind-camera run / foliage | Distant geometry, particles, shadows OK |
| ~130–161 | Late route | Stable character + env; no A81 rect |

Motion strips: `crops/motion_t025s_strip.png`, `crops/motion_t070s_strip.png` (six consecutive centres each).

No additional unexplained black regions, missing character polygons, depth/attachment misses, or texture corruption requiring a new fix were found on this route. Guest XFB softlock after long outdoor remains a known harness limit (A80 watchdog `holdLastGood=0` content stall) — not treated as a renderer visual defect for sign-off.

## Presentation notes

- Sign-off evidence is **guest EFB at XFB present** (same region copied to swapchain). A80 established EFB↔swapchain content correlation for dark-frame diagnosis; this milestone did not re-litigate Wayland alpha/fullscreen.
- Desktop compositor grabs were not archived in-agent (Wayland portal auth). Windowed 1920×1080 Vulkan present with letterboxed 640×480 XFB was logged (`swapchain=1920x1080`).

## Tests / builds

- `scr_a81_*` (outdoor rect, sticky dynamic, isolation, EFB region, default-on): OK
- `scr_a5q_texture_identity_test`, `scr_a5q_texture_retirement_test`, `scr_a5q_efb_copy_correctness_test`: OK
- Linux `SonicColorsRecomp`: OK
- MinGW `SonicColorsRecomp.exe`: OK (compile/link only)
- Native Windows GPU: **UNVERIFIED**

## Limitations (remain open outside A5q outdoor)

- Native Windows / other GPUs not visually verified here.
- No FPS claims.
- Aquarium Park / 60 fps spring issues not in scope.
- Long-run guest softlock under some overlay/script timings still caps wall-clock outdoor length; primary 161 s no-overlay route is the sign-off corpus.

## Captures root

`out/a82_visual_signoff/` — see `INDEX.md`.
