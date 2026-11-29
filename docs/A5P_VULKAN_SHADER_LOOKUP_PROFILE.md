# A5p — Vulkan shader / pipeline warm lookup profile

## Git base

- `origin/main`: `048efca` (PR #8 merged)
- A5o PR #9 head (dependency): `7e257ca` on `a5o-vulkan-shader-geometry-opt`
- A5p branch: `a5p-vulkan-shader-pipeline-cache` stacked on PR #9

## Key semantics (unchanged)

| Key | Fields (shader-/pipeline-visible) |
|---|---|
| `VSKey` | components, numTexGens, dualTex, texMtxInfo[8], postMtxInfo[8], chan[4], numColorChans — zeroed via `memset` in `BuildVSKey` |
| `PSKey` | TEV/ind/order/ksel/alpha/ztex/fog/pixelFormat/dstAlpha/perPixelDepth/texIsDepth — zeroed in `BuildPSKey` |
| `PipeKey` | topo, cull, depthWrite/Test/Compare, colorWriteMask, hasDestAlpha, blendMode, vsHash, psHash — field `operator==` / field hasher (no raw padding) |

Hashing uses FNV-1a over the full `VSKey`/`PSKey` byte image (`HashKeyBytes`). Equality for modules is by hash map key; pipeline equality is exact field compare. Padding does not participate for `PipeKey`; VS/PS keys are fully zero-initialized before field fill.

## Warm path (after A5o sticky)

Per `VkGx_Draw`:

1. **A5p last-key** (opt-in): `memcmp` stored `VSKey`/`PSKey`; on hit reuse hashes + modules (**skip `HashKeyBytes`**).
2. Else hash VS+PS keys.
3. **A5o sticky** (opt-in): hash compare → reuse in-CB modules.
4. **A5p last-N (4)**: hash match → reuse modules (helps A/B alternation sticky misses).
5. Else `unordered_map` module lookup / cold create.
6. Build `PipeKey` → A5o sticky pipe → A5p last-N pipe → map / create.

Key construction (`BuildVSKey` / `BuildPSKey`) remains in the shared renderer / `gx_defer` path; A5p instruments Vulkan-side compare / hash / lookup only.

## Exclusive counters

| Counter | Meaning |
|---|---|
| `shKeyCmpNs` | Last-key `memcmp` |
| `shHashSkip` | Draws that skipped `HashKeyBytes` |
| `shKeyHashNs` | Hash time when hashing ran |
| `shLastHit` / `shLastMiss` | 4-slot last-hash module path |
| `shLookupNs` | `unordered_map` module finds |
| `pipeLastHit` / `pipeLastMiss` | 4-slot last pipe path |
| `pipeLookupNs` | Pipeline map finds |

Present line: `A5p-present:` (with `SCR_A4M_PROF`).

## Switch

`SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1` (default **off**). Independent of `SCR_A5O_VULKAN_SHADER_PIPE_OPT`.
