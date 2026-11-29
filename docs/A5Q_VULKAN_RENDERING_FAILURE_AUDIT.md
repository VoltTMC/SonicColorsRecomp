# A5q — Vulkan rendering failure audit

## Git / PR state (verified)

| Ref | Value |
|---|---|
| `origin/main` | `048efca` — PR **#8 MERGED** |
| A5n | `737db38` (ancestor) |
| A5o / PR #9 | **OPEN** @ `7e257ca` |
| A5p / PR #10 | **OPEN** @ `6a03f73` (base = A5o branch) |
| A5q branch | `a5q-vulkan-rendering-correctness` stacked on A5p |
| Starting commit | `6a03f73` |

Do not modify A5o/A5p branches. Dependent PR targets A5p.

## Historical D3D warning (not Vulkan root cause)

- Known-good: `8991926` · Known-bad: `055a6dc` (A3s topology sentinel) · Fixed: `30c909c`.

## Defect inventory

| Symptom | First confirmed cause | First good/bad (Vulkan) | Status |
|---|---|---|---|
| Texture flicker / alternating contents | RAM tex cache without content hash; key used map index instead of `isCI` | Bad since A4e/A4f Vulkan tex path (`fb39843`/`c7f4220` era); D3D always hashed | **Fixed in A5q** (content-hash) |
| Flicker / missing textured draws under reuse | Present retired `s_texRetire` / EFB copies after present fence but **before** all draw-slot fences | Introduced with deferred tex/EFB destroy; latent with `kFrames=3` + chain | **Fixed in A5q** (WaitAllFrameFences before retire) |
| XFB stream death (`unique_xfb=0`) after A5q retire wait | `WaitAllFrameFences` waited Reset-but-unsubmitted slot fences → GX deadlock | Introduced with first WaitAllFrameFences | **Fixed** (`s_frameFenceSubmitted` + skip recording) |
| Outdoor character wrong colour / flat | Open — lighting and/or texture bind (content-hash insufficient) | Persistent since A4k-era VK outdoor | Open |
| HUD chromatic double-image | Open — EFB/blend suspect | Intermittent outdoor | Open |

## Unoptimised baseline switches

All A5F–A5P opts default **off**. Harness forces them off: `tools/a5q_vulkan_visual_regression.sh switches|unopt`.

Also force-off: `SCR_A4N_DESC_CACHE`, `SCR_A4N_PRESENT_ASYNC`, `SCR_A4M_PRESENT_CHAIN`.

Still active without disable switch: A4g XF ring, A4n `0x680` XF size, A4l inline region EFB copies (use `SCR_A4L_EFB_SYNC=1` for sync baseline).

## Methodology

1. Capture D3D11 + unopt Vulkan with the same input script / shot window.
2. Enable one A5 feature at a time only after unopt baseline is documented.
3. Temporal consecutive-frame metrics for flicker; regional MAE for sky/geom/HUD.

See `A5Q_VULKAN_VISUAL_REGRESSION_RESULTS.md`.
