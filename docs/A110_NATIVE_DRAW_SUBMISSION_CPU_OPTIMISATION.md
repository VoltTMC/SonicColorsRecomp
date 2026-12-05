# A110 — Native Draw Submission CPU Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A109 (`ceaabdc`) — XF seal reuse; deferred Vulkan Execute ruled unsafe.

## Objective

Reduce remaining Flush / `SubmitDraw` exclusive CPU cost under A7r Sync Record→Execute, without deferred execution or ownership-model changes.

## Post-A109 baseline (matched ~80 Mi fifoIn, RTX 3080 TR1)

Exclusive `SealDrawBatch` substages (A110=0, A109 reuse on):

| Stage | Typical ms @ ~80 Mi | Role |
|---|---:|---|
| `sealPipeMs` | ~402–404 | Pipeline Description + Intern |
| `sealMatMs` | ~350–353 | Material seal (FromLegacyConstants + IR/Intern) |
| `sealGeomMs` | ~57–59 | Packed geom arena |
| `sealXfMs` | ~16 | XF snap (A109 reuse already ~66%) |
| `submitSealMs` | ~890–896 | Sum of seals (+ tex/draw cmd) |
| `submitExecMs` | ~800–805 | Vulkan Execute (incl. GPU/submit path) |
| `assembleMs` | ~178–185 | Packet assemble |
| `recordMs` | ~78–85 | FrameCommand Record |

XF miss reasons at matched window: **`xfMissGen` ≈ all misses**, `xfMissPtr=0`, `xfMissFirst=1`. Remaining ~34% XF memcpys are genuine generation changes — not safe to drop via pointer-only or content-blind rules.

SubmitDraw `execMs` includes GPU/queue work; not classified as exclusive CPU render work for optimisation ranking.

## Root cause selected (Candidate D)

`ParamsMatchSlot` (A109 and earlier) required `batch.hasShaderParams`. Flush (`renderer.cpp`) fills `vs`/`ps` + sealed `materialSnap` but **never** pre-fills `shaderParams` / `hasShaderParams`. Consequently `NativeRender_MaterialIsSealed` always missed → every nonempty draw paid full `SealMaterial` (FromLegacyConstants + FromMaterialSnapshot/Intern), even when vs/ps/material/pipeline identity already matched a 2-slot material arena entry.

`matShare` (MaterialSnapshot identity map) was already high; `matAlreadySealed` stayed **0%**.

Candidates deferred:

- **A (further XF reuse):** miss analysis shows gen-driven copies; keep A109 pointer+gen identity.
- **B (geometry copies):** packed A7i/A92 path; no safe copy elimination without lifetime changes.
- **C (SubmitDraw sticky):** A5l already default-on; sealPipe remains large but depends on layout/draw seals.
- **Deferred Execute:** still unsafe (`s_xfSnap` + 2-slot geom borrow).

## Optimisation

Default-on `SCR_A110_MAT_SEAL_REUSE` (`!= '0'`):

1. `ParamsMatchSlot` treats derived `shaderParams` as a pure function of `vs`/`ps`. When A110 is on, Flush-style batches (`!hasShaderParams`) may match a slot that already holds params.
2. On `matAlreadySealed`, `ApplyMaterialSlot` restores full slot state (params + `nativeShader` + keys) so `AssembleDrawPacket` retains UBO contents.
3. `=0` restores the A109 gate (requires `batch.hasShaderParams`).

Preserved: A7r Sync Execute, `s_xfSnap` borrow, 2-slot geom/mat arenas, A109 XF reuse, A108–A101 defaults, A5q CLOSED.

## Matched RTX 3080 results (~80 Mi fifoIn)

| Run | fifoIn | topDecodeMs | xfImmMs | matAlready | matReusePct | sealMatMs | submitSealMs | Imm flushMs |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| baseline_r1 | 80 236 710 | 11403.8 | 591.3 | 0 | 0.0 | 350.0 | 890.4 | 531.7 |
| baseline_r2 | 79 838 538 | 11405.5 | 602.5 | 0 | 0.0 | 352.8 | 896.4 | 541.0 |
| baseline_r3 | 79 742 630 | 11841.8 | 599.0 | 0 | 0.0 | 351.4 | 896.3 | 538.0 |
| after_r1 | 80 032 254 | 11666.4 | 608.6 | 26714 | 9.6 | 324.0 | 873.0 | 547.3 |
| after_r2 | 80 106 403 | 11464.0 | 605.6 | 26752 | 9.6 | 323.4 | 869.9 | 543.3 |
| after_r3 | 79 948 446 | 11714.7 | 609.3 | 26688 | 9.6 | 326.5 | 881.1 | 546.9 |

Means (baseline → after):

- **matReusePct:** 0% → **9.6%** at TR1 enter window (~26.7k of ~278k seals skip full SealMaterial).
- **sealMatMs:** 351.4 → 324.6 (**−7.6%**).
- **submitSealMs:** 894.4 → 874.7 (**−2.2%**).
- **xfImmMs / Imm flushMs:** within noise (softlock timing).

Longer outdoor tails (end-of-run, not matched) reach **~52%** `matAlready` — consecutive draws more often hit the 2-slot material arena. Early TR1 changes materials/viewports frequently, capping matched-window reuse.

XF: `xfMissPtr=0`; generation-driven misses only. A109 reusePct remains ~66.4% at the matched window.

## Lifetime / correctness

- Material slots remain two ping-pong entries; packets still borrow sealed geom/XF until Sync Execute returns.
- Reuse restores slot params onto the batch before Assemble — no empty-parameter packets.
- Changing vs/ps or material identity forces a full reseal (`scr_a110_mat_seal_reuse_test`).
- Shared `s_xfSnap` overwrite hazard unchanged — deferred Execute still unsafe (`scr_a110_draw_state_isolation_test`).

## Tests / builds

- `scr_a110_mat_seal_reuse_test` — Flush-style reuse, param restore, vs/material change reseal.
- `scr_a110_xf_miss_reasons_test` — first / gen / ptr miss counters.
- `scr_a110_draw_state_isolation_test` — mat+XF isolation + Sync SubmitDraw.
- `scr_a110_defaults_on_test` — default-on parse.
- Regression: A109–A101, A99–A97, A94–A87, A81, A83–A86, A7f–A7j, A5g–A5p (Linux).
- MinGW: `SonicColorsRecomp.exe` + A110/A109 linked tests.
- Wine: `--vk-smoke` / PE smoke (see MEASURE).

## Visual

- Early TR1 shots (0180–0205): baseline/after `b−rg` ≈ −14 (no A105 cyan wash).
- Later outdoor: `b−rg` ≈ +5…+10 (fixed regime; wash was ≈+15…+30).
- A81 black-rectangle sticky-state path unchanged by this seal-only change.
- Intermittent VI/XFB softlock (A100) still observed; A98/A99 behaviour preserved.
- Native Windows Vulkan / iGPU: **UNVERIFIED**.

## Remaining bottlenecks

1. `sealPipeMs` (~400 ms @ matched) — largest seal substage; layout-tied pipeline Intern.
2. `submitExecMs` / Vulkan record+submit (~800 ms) — includes GPU waits; Sync only.
3. BP path (`bp` ~9.7–10 s inclusive) still dominates `topDecode` category time.
4. XF gen misses (~34%) — content genuinely changes; dirty-range patch is secondary.
5. Mat reuse capped by 2-slot arena + full ParamsMatchSlot identity (viewport/scissor/constants).

## Evidence

`out/a110_repro/baseline_r{1,2,3}/`, `after_r{1,2,3}/`, mirrored under `baseline/r*`, `after/r*`. Raw logs + `MEASURE.md`.
