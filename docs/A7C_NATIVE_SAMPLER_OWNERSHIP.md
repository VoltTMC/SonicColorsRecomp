# A7c — Native Sampler Ownership

## Identity

Sampler description is **separate** from texture image identity (`key` / `contentHash` / VkImage):

| Field on `GfxTexBind` | Role |
|---|---|
| `wrapU` / `wrapV` | Addressing |
| `magLinear` / `minLinear` / `mipFilter` | Filters |
| `minLod` / `maxLod` / `levels` | LOD |
| `g_config.anisotropy` (A6f) | Applied in `VkGx` `GetOrCreateSampler` when mips + linear |

Flush copies GX `TEX_MODE0`/`MODE1` into these fields. Seal value-copies them onto the sealed bind so later BP mutation cannot affect the draw.

## Vulkan samplers

`VkGx` caches `VkSampler` by a packed key of the sealed fields (+ anisotropy). Equivalent configs share one sampler. `VkGx_ResetSamplers` (launcher AF change) drops the cache; images are unaffected.

A sealed draw observes only its bind’s sampler fields; it does not read live BP at `VkGx_Draw` time.
