# A5o — Vulkan draw performance

## Starting point

| Item | Value |
|---|---|
| `origin/main` start | `048efca8e9340acac0afbb1b1942fbe566f57d2a` (merge PR #8) |
| A5n reference | `737db38c6ee63169f23f628b1b4d280c88c2416e` (ancestor) |
| PR #8 | Intact (`RECOMPLAUNCHER_DATA`, legacy copy, JSON paths) |

## Switches (default off)

| Switch | Effect |
|---|---|
| `SCR_A5O_VULKAN_SHADER_PIPE_OPT=1` | Sticky in-CB VS/FS module + pipeline object reuse (after one key hash) |
| `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=1` | Word-oriented copy for VB/IB payloads ≥ 256 B |

Primary benchmark keeps A5l+A5m+A5n **on**, A5f **off**.

## Matched results (RTX 3080, ~1.21–1.24M draws)

| Metric | A5n baseline (A5o off) | Shader/pipe only |
|---|---:|---:|
| Draws | 1 244 161 | 1 209 181 |
| `shKeyHashNs` ms | 377.6 | 363.5 |
| `shLookupNs` ms | 107.7 | **43.9** (−59%) |
| `shCompileNs` ms | 1846.1 | 1150.6 |
| Sticky sh hit / miss | 0 / 0 | **1 008 682 / 200 499** (~83% hit) |
| `pipeLookupNs` ms | 82.4 | **41.6** (−50%) |
| `pipeCreateNs` ms | 322.6 | 199.6 |
| Sticky pipe hit / miss | 0 / 0 | **999 733 / 209 448** (~83% hit) |
| `geomVbCopyNs` / `geomIbCopyNs` ms | 551 / 74 | 520 / 74 |
| `drawShaderNs` ms | 2423.9 | **1611.9** (−33%) |
| `drawPipeNs` ms | 518.6 | **330.6** (−36%) |
| `drawCopyNs` ms | 700.7 | 666.9 |
| `drawEntryNs` ms | **4543.2** | **3471.3** (−24%) |
| Title unique XFB/s | ~58.5 | ~58.9 |
| Guest VI | ~60 | ~60 |

Geometry-only and combined end-window samples progressed differently (geom-only ~433k draws / more watchdogs; combined ~1.11M). **Do not treat those end windows as matched FPS.** At overlapping draw counts, word-copy vs libc `memcpy` shows **no clear copy-time win** — keep `SCR_A5O_VULKAN_GEOMETRY_COPY_OPT` as an opt-in experiment; primary measured gain is shader/pipe sticky reuse.

A5m soft reclaim: `flushGeom=0` in these runs (32 MiB rings absorbed the working set).

## Memory

Sticky state: two module handles + one `PipeKey` / pipeline handle per recording CB. No unbounded new caches. Geometry opt adds no persistent allocation.

## Remaining bottlenecks

Cold `shCompileNs` / `pipeCreateNs` spikes on new TEV variants; texture/descriptor work; present waits. AMD/RADV and native Windows Vulkan **UNVERIFIED**. Validation not claimed for these performance runs.
