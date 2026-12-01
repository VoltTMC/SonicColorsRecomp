# A5q — Visual regression results

## Status

**Not visually signed off.** Short outdoor `stg110` marker pairs + draw dumps collected (700s long-run deferred). PR #11 texture/lifetime unit tests still pass.

## Git / PR (verified 2026-12-01)

| Ref | Value |
|---|---|
| Branch | `a5q-vulkan-rendering-correctness` |
| Prior tip | `3b052b4` (XFB pace + marker harness) |
| PR #8 | **MERGED** into `main` |
| PR #9 A5o | **OPEN** (untouched) |
| PR #10 A5p | **OPEN** (untouched) |
| PR #11 A5q | **OPEN** (base A5p) |

## Harness

`tools/a5q_vulkan_visual_regression.sh unopt|d3d11|vulkan|compare|pair-index|verify-outdoor|matrix|matrix-run|switches`

Defaults force A5F–A5P off and set:

- `SCR_A5Q_SCRIPT_BY_XFB=1` — input script time = `g_framesPresented/60` (not wall clock).
- `SCR_A1B_POSE_CAPTURE=0` — **required**; A1b pose capture hangs the Vulkan GX thread within ~10s.
- `SCR_A5Q_MIN_OUTDOOR_SEC` — verify floor (default **30** for short investigation; set `700` for long-run acceptance).
- `SCR_A5Q_DRAW_DUMP=1` — bounded outdoor HUD/char JSONL → `out/a5q_draw_dump.jsonl`.

### Sidecar fields (`*.bmp.json`)

`renderer`, `stage`, `xfb`, `xfb_since_stage`, `outdoor_xfb_sec`, `guest_vi`, `script_t`, `script_by_xfb`, `shot_ordinal`, draw/tex/efb/xf counters, `xfGen`, `xfFp`, `xfPos0T`, optional A1b pose fields when enabled.

### Pairing

`compare` / `pair-index` pair by **same stage + nearest `xfb_since_stage`** (+ `script_t`, optional pose/cam/`xfFp`). Rejects unmatched right shots with reasons. Writes `out/a5q_pairs*/pair_index.json` plus diff/overlay/char/hud BMPs. Ordinal MAE is advisory-only when sidecars lack stage.

### Enter-script note

Save-select often highlights empty Data 6; fixture progress is on Data 1. World-map LEFT/UP is nondeterministic (`stg110` vs `stg510`). Gate captures on `stage context 'stg110'` before treating a run as TR1 outdoor.

## Verified PR #11 fixes

| Fix | Evidence |
|---|---|
| contentHash + isCI | Unit `scr_a5q_texture_identity_test`; live `hashMiss≈146`, `texCacheHit` hundreds of thousands |
| All-frame-slot retire | Unit `scr_a5q_texture_retirement_test`; `WaitAllFrameFences` skips unsubmitted slots (`s_frameFenceSubmitted`) |
| Deadlock | Naive wait of Reset fences → `unique_xfb=0`; submitted-only wait restores stream |

## Marker-aligned capture evidence

### Short outdoor run (2026-12-01; 700s deferred)

| Side | Dir | Outdoor XFB | Notes |
|---|---|---|---|
| D3D11 | `out/a5q_d3d11_short` | ~204s (`stg110`×234) | Gated TR1 reference |
| Vulkan unopt | `out/a5q_unopt_short` | ~21s (`stg110`×43) | `SCR_A5Q_DRAW_DUMP=1` → 128 HUD JSONL lines |

### `pair-index` (`out/a5q_pairs_short/`)

- matched=28, rejected=15 (early VK `since` outside D3D outdoor window / `since_tol`)
- Sampled outdoor MAE still high (char/hud regions ~55–120) — **not** visual acceptance; alignment + content both contribute
- Artifacts: `pair_index.json`, `diff/`, `overlay/`, `char/`, `hud/`

### Prior loading-card pairs (2026-11-30)

| sinceL/R | MAE | Notes |
|---|---|---|
| 134/147 | **0.54** | Near-identical act-select card |
| 104/117 | 8.52 | Loading card |

Full prior report: `out/a5q_compare_markers.txt`.

## Character / HUD RCA

| Hypothesis | Result |
|---|---|
| Wall-clock script burns map inputs → wrong stage | **Confirmed** for prior `stg410` runs; fixed by XFB pacing |
| Save/world-map automation flaky (`stg510` vs `stg110`) | **Confirmed**; gate on `stg110` |
| A1b pose on Vulkan | **Confirmed hang** (~10s); keep off |
| DRAW_DUMP on short VK outdoor | HUD dumps present; char heuristic matched 0 lines in 21s window |
| First-divergence (XF→descriptor→VS) | **Not established** on this short pass — no invented fix |

Operator note: gameplay currently looks fine visually; remaining work is optional deeper RCA / longer outdoor, not blocking texture-lifetime fixes.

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

Checklist via `matrix` / `matrix-run`. **Not run** on this short-outdoor pass (deferred with 700s long-run).

## Builds

- Linux clang: pass (`SonicColorsRecomp` + A5q tests).
- MinGW: pass (`out-windows/SonicColorsRecomp.exe`).

## Sign-off checklist

| Scene | D3D | VK | Accepted |
|---|---|---|---|
| Title / menus | partial | partial | no |
| World map | prior | prior | provisional |
| TR1 loading/entry | yes (matched MAE≈0.5) | yes | loading card only |
| TR1 outdoor character | short pairs | short pairs | **no** (not signed off) |
| TR1 outdoor HUD | short pairs + dumps | short pairs + dumps | **no** (not signed off) |

**Do not close A5q / PR #11 as visually complete.** 700s outdoor + full matrix remain optional follow-ups.
