# A5q Short-Capture Diagnostic (stg110 outdoor)

**Date:** 2026-12-01  
**Branch tip analysed:** `6ca1c34` (+ harness/DRAW_DUMP follow-ups)  
**PR #11:** remains OPEN — not visually signed off

## 1. Capture extents

| Side | Dir | Wall timeout | Exit | Stage | XFB range | Outdoor `since` | Outdoor XFB-sec | `script_t` outdoor |
|---|---|---|---|---|---|---|---|---|
| D3D11 | `out/a5q_d3d11_short` | 200s | 124 (timeout) | `stg110` (234 shots); empty stage pre-entry (128) | 1800…22380 | 535…12235 | **203.9s** | 178…373 |
| Vulkan unopt | `out/a5q_unopt_short` | 480s | 124 (timeout) | `stg110` (43 shots) | ~2493…3780 | 27…1287 | **21.4s** | 42…63 |

Both runs ended by **harness `timeout`**, not script end, hang, or XFB stall. Vulkan outdoor progressed at ~2.9–3.2 unique XFB/s until kill (`window closed` after timeout). D3D11 outdoor ≈ realtime.

Input: `tools/a5q_tr1_enter.txt`, `SCR_A5Q_SCRIPT_BY_XFB=1`, `SCR_A1B_POSE_CAPTURE=0`.

## 2. Why Vulkan outdoor was only ~21s

**Harness wall-clock limit**, compounded by slow outdoor XFB:

- `meta.txt`: `timeout=480`, `exit=124`
- Outdoor still advancing (`since` 1227→1287) at kill; not a renderer hang
- At ~3 XFB/s, 700s outdoor needs ≈ `700×60/3 ≈ 14000s` wall (+ entry)
- Prior comment `SCR_A5Q_TIMEOUT=4500` was insufficient for 700s unopt outdoor

Fix: raise Vulkan long-run timeout (≥16000), keep XFB pacing, optional `SCR_A5Q_TAG=*_long`, coarser `SHOTS_EVERY` for storage. Do **not** enable A1b pose capture.

## 3. Script / player / camera coverage

| Field | D3D11 | Vulkan |
|---|---|---|
| Stage entry script_t (first outdoor shot) | 178 | 42 |
| Player/cam pose | `playerPos=[0,0,0]`, `playerOk=0` (A1b off) | same |
| `xfFp` present | yes (all outdoor) | yes |
| Anim state | not in sidecar | not in sidecar |

Entry script position **diverged** between the two short runs (save/world-map nondeterminism). Pose fields are unavailable while A1b stays off — pairing must use `stage` + `script_t` + `xfb_since_stage` (+ soft `xfFp`).

## 4. Pair index: 28 matched / 15 rejected (original)

Original `out/a5q_pairs_short` paired by stage + `xfb_since` with soft `script_t`.

| Metric | Value |
|---|---|
| Reported matched | 28 |
| Rejected | 15 (`since_tol` for early VK vs late D3D window) |
| Typical matched `dScript` | **≈129** |
| Typical matched `dSince` | within 90 |
| `playerDist` / `camDist` | null (pose off) |
| Sample MAE | char≈119, hud≈98 — **not** equivalent-state evidence |

**Verdict:** the 28 “matches” are **not** equivalent game states. Same outdoor stage and nearby `since`, but D3D was ~129s further into the input script (different movement/camera timeline). High MAE is expected and not a clean renderer delta.

Re-pair with hard `SCR_A5Q_SCRIPT_TOL=5` (`out/a5q_pairs_short_scripttol`): **matched=0, rejected=43**, all `script_tol`. Rejected pairs that correctly show state mismatch are **not** failures.

## 5. HUD draw dump (128 records)

Source: `out/a5q_draw_dump.jsonl` (Vulkan short only).

| Axis | Observation |
|---|---|
| Kind | **128 hud / 0 char** |
| XFB span | only **2493–2494** (budget burned in one window) |
| `tev` | all 1 |
| Viewport | all 640×480 |
| Depth | test/write off; compare 7 or 1 |
| Blend modes | 5 values (1213 dominant) |
| Pipelines | 10 unique |
| Descriptor sets | 104 unique (near per-draw churn) |
| VS/PS key hashes | 5 / 8 |
| `tex0` identities | 16 clusters; many EFB-backed mip pyramid scissors; `contentHash=0` on 102/128 (EFB path) |
| Scissor groups | 5 (full-frame + EFB pyramid tiles) |
| `xfPos0` | single constant across all rows |
| Char draws | **none** — heuristic never sampled |

### Sufficiency for first-divergence

**Insufficient.**

Needed next:

1. DRAW_DUMP sampling across outdoor XFBs (char budget + HUD budget per window) — harness/renderer patched (`SCR_A5Q_DRAW_DUMP_EVERY`, split budgets).
2. Matched D3D↔VK draws at equal `script_t` + `since` (requires long paired captures after entry sync).
3. For HUD: KSEL/TEV combiner fields beyond `tev` count; sampler state; dual-renderer dump or D3D sidecar of same keys.
4. For character: ≥1 lit+NRM draw per sample window with `posMtxIdx`/`nrmMtxIdx`, `xfGen`, `xfBindOffset`, descriptor, VS key, matrix sample.

Do **not** blame TEV from this dump alone: records are single-renderer, single-frame HUD-only, no D3D counterpart.

## 6. Character analysis (short)

Short captures do **not** contain matched character draw dumps. Sidecars lack pose matrices. No first-divergence claim through XF→descriptor→VS is justified yet.

## 7. Long-run softlock (found during ≥700s attempt)

First `d3d11_long` (`TIMEOUT=1200`) reached only **79.3s** outdoor then `unique_xfb→0` at `script_t≈248` (double-`A` in walk loop). With `SCRIPT_BY_XFB`, frozen XFB freezes the script, so no further input can dismiss the UI — wall timeout burns idle. Short captures never hit this because they exited earlier or took a different UI path.

Mitigation: omit outdoor `A` taps after script t≥160 in `a5q_tr1_enter.txt` (stick/camera/B boost retained).

## 8. Next capture plan

1. Identical build / ISO / NAND / updated enter script / XFB pacing / markers.
2. D3D11: `SCR_A5Q_TIMEOUT=1200`, `SHOTS_EVERY=120`, `TAG=d3d11_long`, `MIN_OUTDOOR_SEC=700`.
3. Vulkan: `SCR_A5Q_TIMEOUT=16000`, `SHOTS_EVERY=120`, `TAG=unopt_long`, `DRAW_DUMP=1`, same min outdoor.
4. Pair with hard `script_t` gate; then RCA on matched char/HUD draws.

## 9. Completion vs this note

This document satisfies continuation criterion **(1)** short-capture analysis. Criterion **(2)** Vulkan 21s cause is harness timeout + ~3 XFB/s outdoor. Long outdoor, RCA, matrix, and visual sign-off remain open.

## 10. TR1 entry NAND dependency

Fresh `tools/setup_a2g_test_nand.sh` fixtures + world-map LEFT/UP currently bias to `stg510` or no stage.
`out/a1b_nand` (copied to `out/test_nand`) successfully yields `stg110` with `a5q_tr1_enter.txt`.
Do **not** reseed over a working TR1 NAND between paired D3D/VK long runs.
