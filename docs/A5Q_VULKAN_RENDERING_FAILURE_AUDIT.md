# A5q — Vulkan rendering failure audit

## Git / PR state (verified 2026-11-30)

| Ref | Value |
|---|---|
| `origin/main` | PR **#8 MERGED** |
| A5o / PR #9 | **OPEN** |
| A5p / PR #10 | **OPEN** (base = A5o) |
| A5q branch | `a5q-vulkan-rendering-correctness` stacked on A5p |
| Starting tip for this follow-up | `c6d4428` |

Do not modify A5o/A5p branches. Dependent PR targets A5p.

## Defect inventory

| Symptom | Cause | Status |
|---|---|---|
| Texture flicker / alternating contents | RAM tex cache without content hash; key used map index instead of `isCI` | **Fixed** (content-hash) + unit test |
| Flicker under reuse | Present-only retire before other frame-slot fences | **Fixed** (`WaitAllFrameFences`) + unit test |
| XFB stream death after retire wait | Waited Reset-but-unsubmitted fences | **Fixed** (`s_frameFenceSubmitted`) |
| Wrong stage under Vulkan (`stg410`) | Wall-clock input script burns world-map inputs while VK menus are slow | **Mitigated** (`SCR_A5Q_SCRIPT_BY_XFB` → `g_framesPresented/60`) |
| VK hang with A1b pose | `SCR_A1B_POSE_CAPTURE=1` → `unique_xfb=0` within ~10s | **Avoid** (harness forces 0); root hang open |
| Outdoor character wrong colour / flat | Open — needs matched outdoor pairs after pacing fix | Open |
| HUD chromatic double-image | Open — intermittent outdoor | Open |

## Unoptimised baseline switches

All A5F–A5P opts default **off**. Harness forces them off.

Also force-off: `SCR_A4N_DESC_CACHE`, `SCR_A4N_PRESENT_ASYNC`, `SCR_A4M_PRESENT_CHAIN`.

Still active without disable switch: A4g XF ring, A4n `0x680` XF size, A4l inline region EFB copies (`SCR_A4L_EFB_SYNC=1` for sync baseline), A4m XF dedup (default on).

## Methodology

1. Capture D3D11 + unopt Vulkan with **XFB-paced** input (`SCR_A5Q_SCRIPT_BY_XFB=1`).
2. Pair by stage + `xfb_since_stage` sidecars (reject unmatched).
3. Enable one A5 feature at a time only after unopt outdoor baseline is documented.
4. Regional MAE is supporting evidence only.

See `A5Q_VULKAN_VISUAL_REGRESSION_RESULTS.md`.
