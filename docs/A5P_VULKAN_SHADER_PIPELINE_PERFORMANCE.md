# A5p — Vulkan shader/pipeline lookup + cache performance

## Dependency

- `origin/main`: `048efca` (PR #8 merged)
- A5o PR #9 head: `7e257ca` (`a5o-vulkan-shader-geometry-opt`) — **still open at A5p start**; A5p stacked on it
- A5n ancestor: `737db38`
- A5p branch: `a5p-vulkan-shader-pipeline-cache`

## Switches (all default off)

| Switch | Role |
|---|---|
| `SCR_A5O_VULKAN_SHADER_PIPE_OPT` | A5o sticky in-CB modules/pipes (bench baseline includes this **on**) |
| `SCR_A5P_VULKAN_SHADER_LOOKUP_OPT` | Last-key memcmp (skip hash) + 4-slot last-N |
| `SCR_A5P_VULKAN_PIPELINE_CACHE_OPT` | Persistent `VkPipelineCache` |
| `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT` | Unchanged; left **off** in benches |

Also active in benches: A5l, A5m, A5n, A5a–A5k as in `tools/a5p_tr1_bench.sh`.

## Dominant remaining cost (post-A5o audit)

Warm path after sticky (~83% hit): **`HashKeyBytes` on every draw** still dominated fingerprint cost (`shHashMs` ≫ `shLookMs`). Map lookup was secondary. Cold path: SPIR-V + `vkCreateGraphicsPipelines` spikes on new variants; no app `VkPipelineCache` existed before A5p.

## Matched warm-path windows (~1.45–1.55M draws, RTX 3080)

| Metric | A5o baseline | Lookup only | Pipeline cache only† | Cold (lookup+cache, empty disk) | Warm (lookup+cache, seeded) |
|---|---:|---:|---:|---:|---:|
| Draw count | 1 536 551 | 1 450 012 | 1 531 190 | 1 523 161 | 1 543 688 |
| `shHashMs` | 464.6 | 72.7 | 462.8 | 75.0 | 76.9 |
| `shCmpMs` | 0 | 34.1 | 0 | 34.2 | 34.9 |
| `shHashSkip` | 0 | 1 212 634 | 0 | 1 273 956 | 1 289 729 |
| `shLastHit` | 0 | 112 003 | 0 | 118 841 | 121 489 |
| `shLookMs` | 56.9 | 45.5 | 53.9 | 45.9 | 37.2 |
| `pipeLookMs` | 50.4 | 42.0 | 47.9 | 43.4 | 39.0 |
| `pipeCreateMs` | 298.1 | 226.1 | 622.1 | 570.5 | 258.7 |
| `shCompMs` | 2396.5 | 1505.7 | 1339.1 | 557.1 | 1046.8 |
| Cache load B | 0 | 0 | 0 | 0 | 12 904 353 |
| Cache save B | 0 | 0 | 0 | 10 666 451 | 15 223 357 |
| `cacheOk` | 0 | 0 | 0 | 0 | 1 |
| `drawMs` | 5342.8 | 3905.6 | 4582.8 | 3378.3 | 3614.2 |

† Pipeline-cache-only arm was a **first-run empty** cache in this series (no prior blob); higher `pipeCreateMs` reflects different variant discovery, **not** a warm-cache win. Do not treat unmatched end-of-run FPS as A5p gain.

### Per-draw fingerprint (baseline vs lookup)

- Baseline: `shHashMs/draws` ≈ **302 ns**
- Lookup: `(shHash+shCmp)/draws` ≈ **74 ns** (−76% fingerprint CPU)
- `drawMs/draws`: ≈ **3.48 µs → 2.69 µs** (−23%) at these windows

Hash skip ≈ sticky rate (~83%); last-N recovers a large share of sticky misses (alternating keys).

### Cold vs warm disk cache

- Cold: reset blob, `seeded=0`; saves during present (atomic) grew to ~10–15 MiB.
- Warm: `VkPipelineCache ready (seeded=1 bytesLoaded=12904353)`, `cacheOk=1`.
- Early creates: cold first window `pipeCreateMs≈13.9` (23 creates) vs warm `≈1.9` (30 creates).
- At ~1.5M draws: `pipeCreateMs` **570.5 → 258.7** (−55%) with loaded cache. SPIR-V/`shCompMs` still varies with which variants appear first — not claimed eliminated.

Title unique XFB ≈58–60; guest VI ≈60 across successful arms. Geometry copy unchanged (secondary).

## Memory / disk

- Last-key: 1×`VSKey`+`PSKey` + 4 module slots + 4 pipe slots (device-lifetime handles).
- On-disk cache: `UserDir/shadercache_vk/pipeline_cache.bin` (measured ~13–15 MiB after TR1); save bound 32 MiB; persist every 256 presents when dirty + shutdown.

## Correctness / builds

- `scr_a5p_vulkan_shader_pipeline_cache_test` OK; A5c/A5l/A5m/A5n/A5o OK
- Linux clang + MinGW builds OK
- D3D11 smoke: title unique_xfb ≈60
- Vulkan smoke: RTX 3080 init + draws (validation **not** claimed for full TR1)
- AMD/RADV **deferred**; native Windows Vulkan **UNVERIFIED**

## Remaining bottlenecks

- Renderer-side VS/PS key rebuild
- Geometry copy (~copyMs in draw entry)
- Cold SPIR-V for truly new variants
- Occasional pipeline creates even with warm disk cache
