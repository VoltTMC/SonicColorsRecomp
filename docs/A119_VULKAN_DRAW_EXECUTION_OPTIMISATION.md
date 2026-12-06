# A119 — Vulkan Draw Execution: CPU Cost Profiling and Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A118 material seal miss-path.  
**Starting SHA:** `d8ee1b89354f6603dbe922da279f7866818ac649`.

## Exact `execMs` boundaries

| Timer | Location | Scope |
|---|---|---|
| `submitExecNs` → **`execMs`** | `NativeRender_SubmitDraw` / Clear / EFB / XFB | Wall time of `VkGx_ExecuteFrameCommand` (CPU), inclusive of mutex acquire |
| `drawEntryNs` → **`execDrawMs` / A5l `drawMs`** | `VkGx_DrawPacket` after `lock_guard` | Exclusive draw-packet path (subset of draw `execMs`) |
| `recordMs` | `NativeRender_SubmitDraw` | `RecordDraw` only — **outside** `execMs` |

`execMs` is **CPU wall time**, not GPU execution. Mid-frame `vkQueueSubmit` + fence waits appear as `flushWaitMs` inside `drawMs` (0 on this TR1 window). Present-path GPU waits are outside SubmitDraw `execMs`.

Do not compare with long-window `bodyMs` / `prepMs` / `typedMs`.

## Exclusive Vulkan draw breakdown (post-A118 baseline, ~80 Mi)

A5l/A5o substages nested under `drawMs` ≈630 ms (means of 3 valid runs):

| Substage | Mean ms | Role |
|---|---:|---|
| **`shHashMs`** | **173.6** | FNV over interned `VertexProgram`+`PixelProgram` every draw |
| `shMs` (incl. hash) | 195.0 | Shader module resolve |
| `descMs` | 94.0 | Descriptor alloc / sticky |
| `recMs` | 65.5 | `vkCmdBind*` + `vkCmdDrawIndexed` |
| `copyMs` | 44.0 | VB/IB arena memcpy |
| `texMs` / `xfMs` / `pipeMs` | ~70 / ~55 / ~32 | Tex upload, XF slot, pipeline lookup |
| `flushWaitMs` | 0.0 | Mid-frame fence wait (none this window) |

`execMs` ≈821 ms > `drawMs` because SubmitDraw’s exec timer also covers Clear/EFB/XFB `ExecuteFrameCommand` and lock wait.

### Vulkan op activity (baseline)

| Op / counter | Approx @ 80 Mi |
|---|---:|
| Draws | ~278k |
| `bindPipeSkip` / `vpSkip` / `scSkip` | ~233k / ~255k / ~255k (A5l) |
| Desc sticky full / partial / miss | ~6k / ~137k / ~134k |
| `shStickyHit` | ~255k (~92%) |
| Mid-frame flushes | 0 |
| **IR FNV still run every draw** | **278k** |

Largest avoidable CPU cost: **re-hashing immutable interned shader IR** despite sticky module hits.

## Selected optimisation — `SCR_A119_VK_EXEC_OPT` (default-on)

**Skip FNV IR hashing when the sealed `packet.shader` Program\* equals the previous draw’s pointer.**

`NativeShader::Intern` returns immutable process-lifetime copies; pointer equality ⇒ identical vs/ps IR bytes ⇒ identical module-cache hashes.

API: `NativeShader::ResolveVsPsHashes(prog, vsH, psH, cache, reuse)` with `IrHashCache`.

**Invariant:** Never reuse hashes across different Program pointers; `reuse=false` (opt off) always recomputes; null Program clears cache and falls back to VSKey/PSKey hashing. Module/pipeline sticky, descriptor sticky, barriers, Sync Record→Execute, and fence retirement unchanged.

Rejected for this milestone: descriptor/VB/IB bind-skip (recMs only ~65 ms; VB/IB offsets bump every draw) and wait suppression (`flushWaitMs=0`).

## Measurements (RTX 3080 TR1, ~80 Mi)

Methodology: `tools/a119_tr1_bench.sh`; match nearest `A5e-present` `fifoIn≈80e6`. Means of 3 valid baseline × 3 valid after (after_r2 first attempt softlocked early — replaced).

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| **`execMs`** | **821.0** | **676.0** | **−17.7%** |
| **`drawMs`** | **630.3** | **486.9** | **−22.7%** |
| **`shHashMs`** | **173.6** | **20.4** | **−88.3%** |
| **`shMs`** | **195.0** | **41.1** | **−78.9%** |
| desc/copy/rec Ms | 94.0 / 44.0 / 65.5 | 84.6 / 43.6 / 64.1 | noise / flat |
| submitSealMs | 277.3 | 271.4 | −2.1% (noise) |
| assembleMs | 155.2 | 152.3 | −1.9% (noise) |
| sealMatMs | 100.0 | 98.1 | −1.8% (A118 preserved) |

A119: `irPtrSkipPct` ≈ **91.6%** (~253.5k skip / ~27.7k miss). A109–A118 reuse preserved (A112 IR ~100%, A111 ~88.9%, A116 ~69.9%, A118 matAlready 9.6%).

## Tests / builds

- `scr_a119_ir_hash_reuse_test` — pointer hit/miss, opt-off force miss, Intern identity, null clear
- `scr_a119_draw_state_isolation_test` — alternating programs keep correct hashes
- `scr_a119_defaults_on_test`
- Regression A119 + A118–A101 + A99–A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p: **220 OK** (217 + 3)
- MinGW + Wine `scr_a119_*`: OK

## Visual / runtime

`unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0` `DEVICE_LOST` not observed.  
Shot `a119_vk_shot_0180.bmp` `b−0.5(r+g)` ≈ −14…−15 (no A105 cyan).  
VI/XFB softlock intermittent (after_r2 first attempt discarded; replacement valid; A100-stall lines still appear during successful windows). A119 does not claim a fix.  
Native Windows Vulkan / iGPU: **UNVERIFIED**.

## Reproduce

```bash
SCR_A119_RUN=1 bash tools/a119_tr1_bench.sh baseline   # A119=0
SCR_A119_RUN=1 bash tools/a119_tr1_bench.sh after      # A119=1
bash tools/a119_tr1_bench.sh compare
```

Evidence: `out/a119_repro/` + `MEASURE.md`.
