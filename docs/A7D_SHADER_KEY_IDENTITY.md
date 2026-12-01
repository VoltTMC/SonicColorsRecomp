# A7d — Shader Key Identity

## Canonical representation

Reuse existing `VSKey` / `PSKey` (`shadergen.h`) — these already enumerate shader-variant fields (TEV, channels, fog, alpha test, texgens, etc.). No parallel key type.

## Construction

1. Flush: `BuildVSKey` / `BuildPSKey` → `memset(0)` then mask BP/XF into fields.  
2. Seal: copy into `HostShaderIdentity` (shared).  
3. Lookup: FNV-1a hash of each key → mix → map; on hit verify `vs ==` and `ps ==`.

## Collision safety

| Mechanism | Role |
|---|---|
| `operator==` / `memcmp` | Proof of equality |
| FNV hash | Accelerator only |
| Secondary store key | Used if hash bucket occupied by different keys |

Padding: keys are all `uint32_t` fields; Build* zeros the struct first.

## Not shader identity

Blend/depth/cull → `PipeKey` (pipeline cache).  
`VSConstants`/`PSConstants` → per-draw UBO.  
Viewport/scissor → command buffer dynamic state.
