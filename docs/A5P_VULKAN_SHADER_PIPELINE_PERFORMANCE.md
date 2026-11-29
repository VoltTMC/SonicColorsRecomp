# A5p — Vulkan shader/pipeline lookup + cache performance

## Dependency

Stacked on A5o PR #9 (`7e257ca`). `origin/main` @ `048efca` includes PR #8. Do not treat A5p as based on A5n alone.

## Switches (all default off)

| Switch | Role |
|---|---|
| `SCR_A5O_VULKAN_SHADER_PIPE_OPT` | A5o sticky in-CB modules/pipes (baseline for A5p) |
| `SCR_A5P_VULKAN_SHADER_LOOKUP_OPT` | Last-key memcmp (skip hash) + 4-slot last-N |
| `SCR_A5P_VULKAN_PIPELINE_CACHE_OPT` | Persistent `VkPipelineCache` |
| `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT` | Unchanged; no new geom work |

Bench baseline: A5l+A5m+A5n+A5o shader/pipe **on**, A5p **off**.

## Matched warm-path results (fill from `tools/a5p_tr1_bench.sh`)

Environment: NVIDIA RTX 3080, Linux, validation off unless noted.

| Metric | A5o baseline | Lookup only | Pipeline cache only | Combined |
|---|---:|---:|---:|---:|
| Draw count | | | | |
| VS/FS key construction | renderer-side (not in VkGx) | same | same | same |
| `shKeyCmpMs` | | | | |
| `shHashMs` | | | | |
| `shHashSkip` | | | | |
| `shLookMs` | | | | |
| `pipeLookMs` | | | | |
| Sticky hit rate | | | | |
| Last-key / last-N hit | | | | |
| Shader module creations | | | | |
| Pipeline creations | | | | |
| `shCompMs` / `pipeCreateMs` | | | | |
| Cache bytes load/save | | | | |
| `drawMs` (`VkGx_Draw`) | | | | |
| Title unique XFB/s | | | | |
| TR1 mid-band unique XFB/s | | | | |
| Guest VI rate | | | | |

Cold vs warm: clear `shadercache_vk/pipeline_cache.bin` (or `SCR_A5P_VULKAN_PIPELINE_CACHE_RESET=1`) for cold; second run for warm disk cache. Driver-internal caches are separate — do not attribute all cold→warm delta to A5p.

## Remaining bottlenecks

- Renderer-side VS/PS key rebuild (outside VkGx).
- Geometry copy (~15% of draw-entry post-A5o).
- Occasional cold SPIR-V / pipeline create for new TEV variants.
- AMD/RADV and native Windows Vulkan **unverified**.
