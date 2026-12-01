# A7n — Texture Cache Identity and Lifetime

## Layers (unchanged architecture)

| Cache | Key / proof | Owner |
|---|---|---|
| Host pixels (A7c/A7n) | `(imageKey, contentHash)` + exact dims/levels; `MixContentId` accel | `NativeRender` |
| Vulkan images (A5q) | `key` + `contentHash` equality | `VkGx` `s_texCache` |
| Samplers | Wrap/filter/LOD values (+ AF) | `VkGx` sampler map |
| EFB copies | `NativeEfbCopyLookup` (A7m) | `VkGx` EFB cache |

## Collision safety

Hash equality alone never publishes a hit: host path confirms `key`/`contentHash`/levels/dims; Vulkan confirms `contentHash` against the cached entry. CI vs non-CI remain distinguished by the historical `isCI` bit inside `imageKey`.

## Lifetime

- Sealed draws retain host pixel pointers until the next seal overwrites ping-pong slots; prune skips live pointers (A7c).
- `Upload` structs live inside `HostTexPixels`; `nativeUpload` pointers remain valid while the entry is live.
- `VkImage`/`VkImageView` destruction stays deferred across frame-slot fences (A5q); descriptor sticky/cache cleared on retire.
- Failed decode → `AbandonTexDecode` drops unready host entries; no partial Vulkan publish.

## D3D11

Legacy path still decodes via `GXTex_Decode` in the D3D GetTexture path. A7n does not migrate D3D upload; shared decoder source remains `texture_decode.cpp`.
