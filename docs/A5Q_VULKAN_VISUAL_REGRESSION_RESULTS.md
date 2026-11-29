# A5q — Visual regression results

## Harness

`tools/a5q_vulkan_visual_regression.sh unopt|d3d11|compare|matrix|switches`

Default input: `tools/a5q_tr1_enter.txt` (world-map nudge toward Tropical Resort). Override with `SCR_A5Q_INPUT`.

Each `--shots` BMP writes a sidecar `*.bmp.json`:

| Field | Meaning |
|---|---|
| `renderer` | `vulkan` / `d3d11` |
| `stage` | `MusicMod_CurrentStage` (music hint and/or disc-path `stg*`) |
| `xfb` | `g_framesPresented` |
| `xfb_since_stage` | XFBs since stage enter |
| `shot_ordinal` | `xfb / shots_every` |
| draws / tex / efb / xf | Vulkan counters (0 on D3D) |

**compare** pairs by same `stage` + nearest `xfb_since_stage` (not ordinal). Reports sky/geom/hud bands plus `hudTL` and `charC` regions.

## Unit tests

| Test | Covers |
|---|---|
| `scr_a5q_vulkan_render_state_test` | content hash, sticky, XF gen model |
| `scr_a5q_texture_identity_test` | isCI/dims/fmt/mips/TLUT/zero-hash |
| `scr_a5q_texture_retirement_test` | multi-slot retire + skip unsubmitted fences |

## Captures (post deadlock fix)

| Run | Notes |
|---|---|
| Unopt smoke ~90s | `unique_xfb` healthy through outdoor; sidecars present; often `stg410` (Planet Wisp) due to world-map cursor vs D3D timing |
| Earlier unopt | World map OK; outdoor character reddish/flat vs expected lit blue/teal materials |

## Residual defects (blocks sign-off)

1. **Character shading/textures** on outdoor stages — flat reddish/brown body vs D3D reference (lighting and/or texture bind; not fixed by content-hash alone).
2. **HUD** — intermittent chromatic fringing / double-image on some outdoor frames (EFB/blend suspect).
3. **Stage alignment** — menu timing can select Planet Wisp (`stg410`) instead of TR1 (`stg110`); use marker compare, not ordinal MAE.

## Feature isolation matrix

See `tools/a5q_vulkan_visual_regression.sh matrix`. Not yet executed end-to-end after outdoor RCA.

## Sign-off

**Not complete.** Texture identity + lifetime + fence-wait deadlock fixes are in; outdoor character/HUD parity vs D3D11 remains open.
