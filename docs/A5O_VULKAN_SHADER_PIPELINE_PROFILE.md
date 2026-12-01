# A5o — Vulkan shader / pipeline profile

## Path (per `VkGx_Draw`)

1. Fingerprint `batch.vsKey` / `batch.psKey` (`HashKeyBytes`, FNV-1a).
2. Resolve `VkShaderModule` via `s_vsModuleCache` / `s_fsModuleCache` (miss ⇒ GLSL → SPIR-V → `vkCreateShaderModule`).
3. Build `PipeKey` (topo/cull/blend/depth + vs/ps hashes).
4. Resolve `VkPipeline` via `s_pipes` (miss ⇒ `vkCreateGraphicsPipelines`).
5. A5l may skip redundant `vkCmdBindPipeline` when the bound pipe is unchanged.

## Exclusive counters

| Counter | Meaning |
|---|---|
| `shKeyHashNs` | Key fingerprint only |
| `shLookupNs` | Module map finds |
| `shCompileNs` | GLSL + SPIR-V + module create |
| `shStickyHit` / `shStickyMiss` | A5o in-CB module reuse |
| `pipeKeyNs` | `PipeKey` construction |
| `pipeLookupNs` | Pipeline map find |
| `pipeCreateNs` | `vkCreateGraphicsPipelines` |
| `pipeStickyHit` / `pipeStickyMiss` | A5o in-CB pipeline object reuse |
| `drawShaderNs` / `drawPipeNs` | Parent exclusive walls |

Present line: `A5o-present:` (with `SCR_A4M_PROF`).

## Observed cost shape (post-A5n)

Warm draws spend material time in **double key hashing** (Draw hashed, then `GetOrCreateShaderModules` hashed again) and **unordered_map lookups** even when A5l already skips the bind. Cold gameplay spikes remain in `shCompileNs` / `pipeCreateNs` when new TEV variants appear.
