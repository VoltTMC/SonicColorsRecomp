# A121 — Vulkan Texture Execution: Resource Preparation and State Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A120 descriptor sticky bookkeeping skip.  
**Starting SHA:** `6e02ae0c1a96ef245f756ade55b9bf6f379ffd5e`.

## Exact `texMs` boundaries

| Timer | Location | Scope |
|---|---|---|
| `drawTexNs` → **`texMs`** | `VkGx_DrawPacket` loop over 8 texmaps | Exclusive CPU inside `drawMs`: `UploadTex` + `GetOrCreateSampler` (or A121 sticky reuse) |
| `texLookupNs` → **`lookMs`** | `UploadTex` texCache map find | Nested in `texMs` (cache-hit path; skipped on sticky hit) |
| `texUploadNs` → **`upMs`** | Staging memcpy + `CreateImg2D` + barriers + `vkCmdCopyBufferToImage` | Nested in `texMs` (miss / new content only) |
| `texEfbNs` → **`efbMs`** | `LookupEfbCopyLocked` | Nested in `texMs` |
| `texSampNs` → **`sampMs`** | `GetOrCreateSampler` | Nested in `texMs` (skipped on sticky hit) |

**Not in `texMs`:** descriptor set build/bind (`descMs` / `recMs`), VB/IB copy (`copyMs`), GPU execution.

Do not sum nested timers into exclusive `texMs`. `execMs` remains CPU `VkGx_ExecuteFrameCommand` (not GPU).

## Fresh post-A120 texture breakdown (~80 Mi TR1)

Baseline = A120 stack + `SCR_A121_VK_TEXTURE_OPT=0` (means of 3 runs; A5l `texMs`):

| Component | Approx ms | Role |
|---|---:|---|
| **`texMs`** | **111.5** | Full resolve loop |
| `upMs` | ~60–82 | ~229 real uploads (CreateImg + staging + barriers) |
| `sampMs` | ~11 | Sampler cache map find per used map |
| `lookMs` | ~6 | texCache hit map find (~208k hits, 99.9% of non-EFB) |
| `efbMs` | ~2.6 | ~97k EFB-copy lookups |
| Remainder | ~20 | Loop / MonoNs / unused-slot handling |

Uploads are rare but expensive. The avoidable CPU cost on the hot path is **repeated texCache + sampler map resolution** for unchanged key+contentHash+sampler across consecutive draws in the same recording CB.

## Texture identity and lifetime

| Field | Role |
|---|---|
| `GfxTexBind.key` | Cache identity (addr\|fmt\|w\|h\|…) |
| `GfxTexBind.contentHash` | Required for cache / sticky hit (0 ⇒ incomplete ⇒ miss) |
| `GfxTexBind.efbCopyAddr` | EFB snapshot path — **never sticky** (view can change under same dest) |
| Sampler fields | wrap/filter/mip/aniso key + exact minLod/maxLod |
| `VkImageView` / `VkSampler` | Handles consumed by A120 `DescCacheKey` |
| texCache entry | Retained until content hash miss; prior image retired to fence queue |
| Sticky tex slots | CB-local; cleared via `InvalidateStickyDesc` (new CB, tex retire, EFB paths, …) |

Immutable after upload until content hash changes: image + view for that key. Replacement queues old image for fence retirement and clears sticky + desc sticky (A120 identity still sees new views).

## Selected optimisation — `SCR_A121_VK_TEXTURE_OPT` (default-on)

**CB-local sticky image-view + sampler per texmap** when `key`, `contentHash` (≠0), sampler cache key, and lod match the previous draw in the same recording CB.

**Invariant:** Sticky hit returns the same view/sampler handles `UploadTex`/`GetOrCreateSampler` would return. EFB always re-resolves. `contentHash==0` never sticky. Tex retire / CB reset invalidates sticky. A120 `DescCacheKey = xfOff + 8×(view,sampler)` still misses when any view/sampler changes. Sync Record→Execute unchanged. Uploads still run whenever the content-hash cache misses.

## Measurements (RTX 3080 TR1, ~80 Mi)

Methodology: `tools/a121_tr1_bench.sh`; match nearest `A5e-present` `fifoIn≈80e6`. Means of 3 baseline × 3 after.

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| **`execMs`** | **681.4** | **662.9** | **−2.7%** |
| **`drawMs`** | **491.5** | **473.0** | **−3.8%** |
| **`texMs`** | **111.5** | **89.4** | **−19.8%** |
| `lookMs` | 6.1 | 1.3 | **−79%** |
| `sampMs` | 11.1 | 5.8 | **−48%** |
| `upMs` | ~71 | ~62 | noise / load (uploads still ~229) |
| `descMs` / `recMs` / `copyMs` / `pipeMs` | 68.6 / 68.0 / 44.6 / 33.2 | 68.9 / 70.2 / 44.3 / 33.3 | flat |
| `submitSealMs` / `assembleMs` | 278.8 / 159.5 | 278.0 / 160.7 | flat |

### Operation counts (@ ~80 Mi)

| Counter | Baseline | After |
|---|---:|---:|
| stickyPct | 0% | **≈55.8%** |
| stickyHit / stickyMiss | 0 / ~305k | ~170k / ~135k |
| texCacheHits (map finds) | ~208k | ~38k (sticky bypass) |
| texUp / efbLook | ~229 / ~97k | ~229 / ~97k |
| Barriers / copies on upload | unchanged | unchanged |

A109–A120: irPtrSkipPct ≈91.8%; A120 stickyFull=0; descMs stable; A112/A111/A116/A118 preserved.

## Tests / builds

- `scr_a121_sticky_tex_test` — hit/miss, content/key/sampler/lod, EFB force, hash0, invalidate, slots, opt-off
- `scr_a121_draw_state_isolation_test` — cross-slot + CB reset isolation
- `scr_a121_defaults_on_test`
- Regression A121 + A120–… + A5p: **227 OK** (224 + 3)
- MinGW + Wine `scr_a121_*`: OK

## Visual / runtime

`unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0` `DEVICE_LOST` not observed.  
Shot `a121_vk_shot_0180.bmp` `b−0.5(r+g)` ≈ −33 (no A105 cyan).  
VI/XFB softlock intermittent (not observed on these windows; not claimed fixed).  
Native Windows Vulkan / iGPU: **UNVERIFIED**.

## Reproduce

```bash
SCR_A121_RUN=1 bash tools/a121_tr1_bench.sh baseline   # A121=0
SCR_A121_RUN=1 bash tools/a121_tr1_bench.sh after      # A121=1
bash tools/a121_tr1_bench.sh compare
```

Evidence: `out/a121_repro/` + `MEASURE.md`.
