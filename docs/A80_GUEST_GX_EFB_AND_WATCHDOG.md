# A80 — Guest GX/EFB rendering correctness and bad-frame recovery

**Baseline:** A7z `d4797ed`  
**Tip:** this commit on `main`

## Pipeline finding (proven)

Correlated RTX 3080 captures under `out/a80_repro/`:

| Stage | Dark / sparse boot frames | Content frames |
|---|---|---|
| EFB (`SCR_VK_SHOT`) | Near-black / pure black | Splash, cinematic, logo, menus |
| Swapchain (`SCR_A7Y_SWAP_DUMP`) | Matches EFB mean class | Matches EFB |
| Desktop | Matches swapchain (A7z) | Matches |

**First missing stage for pure-black XFBs is the EFB itself** (guest clear / dark draws before XFB), not EFB→XFB conversion and not Wayland presentation. Boot near-black frames with ~70 draws/XFB classify as `Content` (drawn dark), not `ClearOnly`.

Boot sequence inspection (`swap_101…461`): intentional fades and splash blanks sit between bright splash, Sonic Team logo, and cinematic content.

### Outdoor Tropical Resort (default A5l–A5p)

`out/a80_repro/tr1/` (XFB-paced `a5q_tr1_enter.txt`, defaults on): reached `stg110`. EFB shots show environment + HUD, but a **solid black axis-aligned rectangle** (~104×72 at ~x=250,y=288) occludes Sonic’s body (`efb_0025`…`efb_0029`, center dark ≈9–10%).  

Unopt A5q short outdoor (`a5q_vk_shot_0105`, center dark 0%) does **not** show that box. Defect is therefore in the guest EFB under default opts (or opt interaction), **before** XFB copy. A5q outdoor visual sign-off remains **open**; A80 does not claim gameplay visual acceptance.

## Watchdog / freeze

`WatchdogThread` only logs when `g_framesPresented` stalls; it does not retain frames. The compositor keeps the last presented swapchain image when unique XFB stops — that is the “frozen bad frame”.

### Fix (enabled by default)

`runtime/debug/a80_frame_health.*`:

- Classifies each XFB by **draws-since-colour-clear** (not brightness).
- `Content` → updates last-good XFB index.
- First `ClearOnly` after content → **hold last-good** (skip swapchain update) so a stall cannot freeze a just-cleared black incomplete frame.
- Later clear-only XFBs present normally (intentional multi-frame blanks/fades).
- Watchdog stall arms recovery counters; next content XFB counts `recoverySuccess`.

Diagnostics: `SCR_A80_FRAME_DIAG=1`. Counters via `A80_Stats()`.

A5l–A5p remain **enabled by default**. No wholesale opt disable.

## Tests

| Test | Checks |
|---|---|
| `scr_a80_frame_health_watchdog_test` | clear-only vs content, hold-once, stall→recovery |
| `scr_a80_efb_xfb_correlation_test` | measured EFB≡swapchain means; black originates in EFB |
| `scr_a80_gx_state_invalidation_test` | sticky miss on view/XF change; A5n full confirm; pipe key bits |

## Constraints preserved

Vulkan-only GX→NativeRender→Vulkan; A7 seals; FenceEpochModel; sync Record→Execute; no Wayland/swapchain changes in this milestone.
