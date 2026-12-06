# A120 — Vulkan Descriptor Preparation and Reuse Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A119 IR Program* FNV skip.  
**Starting SHA:** `9f72b32cfa7ef16e4e13a091ec5939452b14340b`.

## Exact `descMs` boundaries

| Timer | Location | Scope |
|---|---|---|
| `drawDescNs` → **`descMs`** | `VkGx_DrawPacket` around `AllocDrawDescriptors` (incl. desc-exhaust flush retry) | Exclusive CPU wall inside `drawMs` |
| `descSerializeNs` → **`serMs`** | Inside `AllocDrawDescriptors` | DynUbo serialize/memcpy (**nested in** `allocMs` / `descMs`) |
| `descAllocNs` → **`allocMs`** | DynUbo slot align + serialize | Inclusive of `serMs` (**nested in** `descMs`) |
| `descUpdateNs` → **`updateMs`** | `vkUpdateDescriptorSets` on sticky miss | Exclusive (**nested in** `descMs`; miss path only) |

**Not in `descMs`:** `vkCmdBindDescriptorSets` / draw recording (`recMs`), texture resolve (`texMs`), XF slot (`xfMs`), GPU work.

Do not sum nested timers into `descMs`. `execMs` remains CPU `VkGx_ExecuteFrameCommand` (not GPU).

## Fresh post-A119 descriptor breakdown (~80 Mi TR1)

A5l exclusive substages under `drawMs` (baseline means of `baseline_r2`+`baseline_r3`; `baseline_r1` discarded as softlock/window outlier with `shMs≈103`):

| Substage | Mean ms | Notes |
|---|---:|---|
| **`descMs`** | **90.8** | AllocDrawDescriptors |
| sticky full / partial / miss | ~6.1k / ~137.5k / ~134.2k | Full sticky ≈2% |
| `descUp` (updates) | ~134.2k | Miss path only |
| `recMs` / `copyMs` / `texMs` / `xfMs` / `pipeMs` | ~63 / ~43 / ~79 / ~84 / ~31 | Outside A120 target |
| `shHashMs` (A119) | ~19.4 | irPtrSkipPct ≈91.9% |

Profile of `AllocDrawDescriptors`:

1. Build `DescCacheKey` = XF offset + 8×(`VkImageView`,`VkSampler`).
2. A5l full sticky: key + `Parameters` (~744 B) + sealed `Bindings` (~336 B) → reuse set **and** dynOffs (skip UBO write). Rare (~2%).
3. Serialize `VertexParams`/`FragmentParams` into mapped dynUbo.
4. A5l partial sticky: key match → reuse set, new dynOffs; refresh sticky params/bindings.
5. Miss: allocate per-frame set, `vkUpdateDescriptorSets` (XF SSBO + 2× dynamic UBO + 8 combined image-samplers).

Bulk-only UBO memcpy (`after_bulk_r*`) left `descMs` flat (−0.4%). Dominant avoidable cost: **sticky params/bindings value-copy + full-sticky memcmp** on the ~98% partial/miss path (~1 KiB/draw).

## Descriptor identity and lifetime

| Field | Role |
|---|---|
| `DescCacheKey.xfOff` | XF SSBO slot offset |
| `DescCacheKey.views[8]` / `samps[8]` | Image-view + sampler handles (replacement → new handles → miss) |
| Dynamic UBO offsets | Bind-time; rewritten every non-full-sticky draw |
| `Parameters` / `Bindings` | Affect UBO **contents**, not set layout; stored only for full sticky when opt off |
| Descriptor-set layout | Fixed A7p layout (XF + VS/PS dyn UBO + 8 CIS) |
| Pool / sets | Per-frame ring; reset after fence retirement |
| Sticky | CB-local; `InvalidateStickyDesc` on new CB / EFB retire / tex replace |

Immutable after creation: interned IR, sealed packet params for the draw, image-views/samplers until resource replace. Sets are not updated while referenced by an in-flight CB (miss allocates a fresh set from the frame pool; sticky reuse only within the current recording CB after prior writes). A4n map cache remains default **off**.

## Selected optimisation — `SCR_A120_VK_DESCRIPTOR_OPT` (default-on)

1. **Bulk dynUbo serialize** when `VertexParams`/`FragmentParams` are layout-identical to `Gpu*Ubo` (skips stack temps + field-wise Serialize).
2. **Skip sticky params/bindings refresh** on partial/miss; **disable full sticky** under the opt (partial key-only set reuse retained).

**Invariant:** Descriptor-set **Vulkan contents** (XF buffer/range, dynUbo buffer/range, image-views, samplers, layouts) unchanged for a given key. DynOffs still update every serialize. View/sampler/XF changes still miss. Opt-off restores full sticky + field-wise serialize. No bind-skip, no unbounded cache, Sync Record→Execute preserved.

Rejected / deferred: enabling A4n desc map cache (known hang risk); skipping `vkCmdBindDescriptorSets` (recMs; requires full CB state proof).

## Measurements (RTX 3080 TR1, ~80 Mi)

Methodology: `tools/a120_tr1_bench.sh`; match nearest `A5e-present` `fifoIn≈80e6`. Baseline = A119 stack + `SCR_A120_VK_DESCRIPTOR_OPT=0` (`baseline_r2`+`r3`). After = opt=1 (`after_r1`–`r3`). Bulk-only experiment preserved under `after_bulk_r*`.

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| **`execMs`** | **683.5** | **639.2** | **−6.5%** |
| **`drawMs`** | **492.2** | **446.3** | **−9.3%** |
| **`descMs`** | **90.8** | **66.5** | **−26.7%** |
| `recMs` / `copyMs` / `texMs` / `pipeMs` | 63.4 / 43.0 / 78.5 / 30.6 | 65.6 / 44.0 / 76.2 / 31.4 | noise (±3%) |
| `shHashMs` / irPtrSkipPct | 19.4 / 91.9% | 19.3 / 91.8% | A119 intact |
| `submitSealMs` / `assembleMs` | 271.6 / 153.3 | 277.4 / 154.9 | +2% / +1% noise |

### Descriptor substages (after @ ~80 Mi)

| Timer | Mean ms | Nesting |
|---|---:|---|
| `descMs` | 66.5 | exclusive |
| `allocMs` (incl. `serMs`) | 20.6 | ⊂ descMs |
| `serMs` | 9.7 | ⊂ allocMs |
| `updateMs` | 25.3 | ⊂ descMs (miss) |

### Operation counts (@ ~80 Mi)

| Counter | Baseline | After |
|---|---:|---:|
| stickyFull | ~6.1k | **0** (by design) |
| stickyPart | ~137.5k | ~143.6k |
| stickyMiss / descUp | ~134.2k | ~134.2k |
| uboBulk | n/a | ~269k (= draws in A120 window) |
| Descriptor binds | unchanged (still every draw in `recMs`) | |

Partial sticky rate ≈51.7% of draws; miss ≈48.3%. Full sticky traded (~2%) for skipping ~1 KiB sticky refresh on every draw.

`xfMs` also fell vs this OPT=0 baseline (~84→59); A119 after windows were already ~55–57 ms — treat as load/window variance, not claimed A120 XF work.

## Tests / builds

- `scr_a120_desc_ubo_bulk_test` — bulk ≡ field-wise Gpu UBO; layout contract; param change visible
- `scr_a120_sticky_bookkeeping_test` — full/partial/miss; view/samp/xf/bindings/params; invalidate; opt skip store; opt-off restore
- `scr_a120_draw_state_isolation_test` — consecutive bulk serializations isolated
- `scr_a120_defaults_on_test`
- Regression A120 + A119–A101 + A99–A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p: **224 OK** (220 + 4)
- MinGW + Wine `scr_a120_*`: OK

## Visual / runtime

`unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0` `DEVICE_LOST` not observed.  
Shot `a120_vk_shot_0180.bmp` `b−0.5(r+g)` ≈ −33 (no A105 cyan).  
VI/XFB softlock intermittent (not observed on these three after windows; not claimed fixed).  
Native Windows Vulkan / iGPU: **UNVERIFIED**.

## Reproduce

```bash
SCR_A120_RUN=1 bash tools/a120_tr1_bench.sh baseline   # A120=0
SCR_A120_RUN=1 bash tools/a120_tr1_bench.sh after      # A120=1
bash tools/a120_tr1_bench.sh compare
```

Evidence: `out/a120_repro/` + `MEASURE.md`.
