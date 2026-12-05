# A113 — Native Draw Assembly Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A112 material miss-path IR reuse; residual `sealMatMs` ~165 ms; `assembleMs` ~176–203 ms.

## Objective

Cut exclusive CPU cost of `AssembleDrawPacket` under A7r Sync without deferred execution or ownership changes.

## Post-A112 profile (matched ~80 Mi, RTX 3080)

| Stage | Mean ms | Role |
|---|---:|---|
| `sealMatMs` | ~167 | Residual: irMs≈6 + paramMs≈15 + ~145 ms equality/slot/Apply |
| `assembleMs` | ~203 | Packet assembly (exclusive; **not** inside `submitSealMs`) |
|  `retainMs` | ~59 | BuildPacketRetains — geom/XF pointers flip every Sync draw |
|  `rtMs` | ~41 | SealPrimary + Intern + pipeline compat |
|  `layMs` | ~23 | FromProgram + Intern |
|  `copyMs` | ~20 | Packet field / Parameters copies |
|  `bindMs` | ~9 | BuildBindings |
| `submitSealMs` | ~432 | SealDrawBatch only |
| `submitExecMs` | ~830 | Vulkan Sync wall |

Residual sealMat after A112 is dominated by `ParamsMatchSlot` / slot fill / `ApplyMaterialSlot` copies — not IR. Assembly offered clearer pure-function reuse.

## Selected optimisation

Default-on `SCR_A113_ASM_REUSE`:

1. Sticky `NativeResource::Layout*` keyed by `Program*` (Layout is a pure function of IR).
2. Sticky primary `NativeRenderTarget::Target*` keyed by live primary generation + pipeline pointer (skip SealPrimary/Intern/compat).
3. `SubmitDraw` assembles directly into `s_lastPacket` so Sync `RecordDraw` needs no 5 KiB mirror copy for `LastDrawPacket`.

Bindings sticky via full `GfxTexBind[8]` memcmp (~2.6 KiB/draw) was prototyped and **rejected**: TR1 bindMs rose 9.3→17.6 ms. Always `BuildBindings`.

Retains always rebuild (geom/XF arena pointers change every draw under Sync).

## Matched RTX 3080 results

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| assembleMs | 202.9 | 156.8 | **−23%** |
| layMs | 22.8 | 8.3 | **−64%** |
| rtMs | 41.4 | 10.1 | **−76%** |
| layPct | 0 | **91.7%** | |
| rtPct | 0 | **89.0%** | |
| A110/A111/A109 reuse | 9.6 / 88.7 / 66.4 | preserved | |

Evidence: `out/a113_repro/` + `MEASURE.md`.

## Lifetime / correctness

- Sticky Layout/RT are interned immutable pointers.
- Primary RT sticky invalidates when `CurrentPrimary()` generation changes.
- Sync Execute still completes before `SubmitDraw` returns; `cmd.draw` may reference `s_lastPacket`.
- A112/A111/A110/A109 defaults unchanged.

## Tests / builds

- `scr_a113_asm_reuse_test` — layout/RT sticky; SubmitDraw lastCopy=0; new Program forces layout miss
- `scr_a113_draw_state_isolation_test` — consecutive SubmitDraw params isolation
- `scr_a113_defaults_on_test`
- Regression A113–A101 / A99–A97 / A94–A87 / A81 / A83–A86 / A7f–A7j / A5g–A5p (**224 OK**)
- MinGW + Wine A113 tests OK

## Visual / platform

- Shots 0180: `b−rg` ≈ −31 (no A105 cyan)
- A81 path unchanged
- A100 VI/XFB softlock intermittent
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Remaining bottlenecks

1. `submitExecMs` / Vulkan Sync (~830 ms)
2. Residual `sealMatMs` (~165 ms) — equality/slot/Apply bookkeeping
3. `asmRetainMs` (~58 ms) — per-draw retain rebuild
4. `sealPipeMs` residual (~112 ms)
5. Flush `prepMs` outside SubmitDraw
