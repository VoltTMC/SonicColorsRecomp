# A5q — Visual regression results

## Status

**Not visually signed off.** TR1 outdoor character/HUD acceptance still open. Marker-aligned harness now reaches `stg110` on both renderers when XFB-paced.

## Git / PR (verified 2026-11-30)

| Ref | Value |
|---|---|
| Branch | `a5q-vulkan-rendering-correctness` |
| Prior tip | `c6d4428` (deadlock + sidecars) |
| PR #8 | **MERGED** into `main` |
| PR #9 A5o | **OPEN** |
| PR #10 A5p | **OPEN** (base A5o) |
| PR #11 A5q | **OPEN** (base A5p) |

## Harness

`tools/a5q_vulkan_visual_regression.sh unopt|d3d11|compare|matrix|matrix-run|switches`

Defaults force A5F–A5P off and set:

- `SCR_A5Q_SCRIPT_BY_XFB=1` — input script time = `g_framesPresented/60` (not wall clock).
- `SCR_A1B_POSE_CAPTURE=0` — **required**; A1b pose capture hangs the Vulkan GX thread within ~10s.

### Sidecar fields (`*.bmp.json`)

`renderer`, `stage`, `xfb`, `xfb_since_stage`, `guest_vi`, `script_t`, `script_by_xfb`, `shot_ordinal`, draw/tex/efb/xf counters, `xfGen`, `xfPos0T`, optional A1b pose fields when enabled.

### Pairing

`compare` pairs by **same stage + nearest `xfb_since_stage`** (+ playerPos when both `playerOk`). Rejects unmatched right shots. Ordinal MAE is advisory-only when sidecars lack stage.

## Verified PR #11 fixes

| Fix | Evidence |
|---|---|
| contentHash + isCI | Unit `scr_a5q_texture_identity_test`; live `hashMiss≈146`, `texCacheHit` hundreds of thousands |
| All-frame-slot retire | Unit `scr_a5q_texture_retirement_test`; `WaitAllFrameFences` skips unsubmitted slots (`s_frameFenceSubmitted`) |
| Deadlock | Naive wait of Reset fences → `unique_xfb=0`; submitted-only wait restores stream |

## Marker-aligned capture evidence (2026-11-30)

### D3D11 (XFB-paced, first good run)

- Entered `stg110`; 61 staged shots; later frames `playerOk=1`.
- Outdoor reference exported: `out/a5q_evidence/d3d_stg110_since*.png` (correct blue Sonic + HUD).

### Vulkan unopt (XFB-paced, 480s)

- Entered **`stg110`** (not `stg410`) at `script_t≈80`.
- 6 staged shots (`since` 27…177) — act-select / title-card; timeout before sustained outdoor walk.
- `hashMiss=146` stable.

### Matched pairs (stage + since)

| sinceL/R | MAE | Notes |
|---|---|---|
| 134/147 | **0.54** | Near-identical act-select card |
| 104/117 | 8.52 | Loading card |
| 164/177 | 173 | Intra-stage timing drift (D3D still on card; VK on Sonic title pose) |

Full report: `out/a5q_compare_markers.txt`.

## Character / HUD RCA (open)

| Hypothesis | Result |
|---|---|
| Wall-clock script burns map inputs → wrong stage | **Confirmed** for prior `stg410` runs; fixed by XFB pacing → `stg110` |
| `Perf_XfbFrameIndex` pacing freezes mid-load | **Confirmed** on one D3D run; pace now uses `g_framesPresented` |
| A1b pose on Vulkan | **Confirmed hang** (~10s, `unique_xfb=0`); keep off |
| contentHash alone fixes outdoor character | **Insufficient** historically; need matched outdoor gameplay pairs |
| XF SSBO lifetime (A4g class) | No new evidence on unopt path; ring + memcmp intact |
| TEV/HUD separate from character | Still open — need outdoor HUD region pairs |

Historical A4k VK outdoor still (`out/a5q_evidence/a4k_vk_sample.png`) shows recognisable Sonic + HUD; remaining defects may be subtler than pre-hash flicker.

## Unit tests

| Test | Result |
|---|---|
| `scr_a5q_texture_identity_test` | ok |
| `scr_a5q_texture_retirement_test` | ok |
| `scr_a5q_vulkan_render_state_test` | ok |
| `scr_a5q_xf_state_correctness_test` | ok |
| `scr_a5q_tev_hud_state_test` | ok |
| `scr_a5q_efb_copy_correctness_test` | ok |

## Feature isolation matrix

Checklist via `matrix` / `matrix-run`. **Not completed end-to-end** for outdoor character/HUD cells after XFB-pace fix. Baseline unopt already incorrect historically; matrix still required before sign-off.

## Builds

- Linux clang: pass (`SonicColorsRecomp` + A5q tests).
- MinGW: pass (`out-windows/SonicColorsRecomp.exe`).

## Sign-off checklist

| Scene | D3D | VK | Accepted |
|---|---|---|---|
| Title / menus | partial | partial | no |
| World map | prior | prior | provisional |
| TR1 loading/entry | yes (matched MAE≈0.5) | yes | loading card only |
| TR1 outdoor character | D3D evidence | incomplete outdoor | **no** |
| TR1 outdoor HUD | D3D evidence | incomplete outdoor | **no** |

**Do not close A5q / PR #11 as visually complete.**
