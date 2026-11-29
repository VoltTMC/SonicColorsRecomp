# A5q — Texture and descriptor correctness

## Defect: texture flicker / alternating contents

### First known behaviour

Vulkan RAM textures were keyed by guest address + format + size, then **kept forever** without content validation. D3D11 `GetTexture` hashes guest RAM (and TLUT for CI) and reuploads when the hash changes.

### Root cause

In `renderer.cpp` Vulkan Flush path (pre-A5q):

```text
key = addr | fmt | w | h | hasMips | mapIndex   // map index ≠ D3D isCI bit
UploadTex: if s_texCache[key] → return view     // no content hash
A5k: if TexCacheHas(key) → skip GXTex_Decode    // skip made stale hits worse
```

Guest code routinely reuses the same EA for new texture bytes. Vulkan kept sampling the first upload → flicker / wrong textures / “missing” geometry that was textured with garbage/white.

EFB-copy textures already had A4i `ramHash` invalidation; **CPU textures did not**.

### Fix (A5q)

1. Align key with D3D: `isCI` in bit 59 (not map index).
2. Compute `contentHash = Hash64(guest tex bytes)` (+ TLUT/tlutFmt for CI) before decode.
3. Store hash on `TexCacheEntry`; hit only when `key` **and** `hash` match.
4. On hash miss: retire previous `VkImage` (deferred destroy after GPU wait), invalidate sticky descriptors / desc cache, reupload.
5. A5k skip-decode uses `VkGx_TexCacheValid(key, hash)` only.

### Descriptor findings

- `DescCacheKey` uses XF offset + 8× image view + sampler handles (identity of bound views).
- A4n map cache remains **default off** (hang history).
- A5l sticky reuse compares full key + VS/PS constants; A5q invalidates sticky on tex retire.
- Sticky is command-buffer local via `InvalidateStickyDesc` on drain / soft-submit / EFB retire.

### Counters

- `texCacheHits` — content-validated reuse
- `texCacheHashMiss` — key present, guest contents changed
- Present log: `texCacheHit/hashMiss=…` on the `vulkan gx:` line

### Lifetime coupling

Hash-miss retire pushes the previous `VkImage` to `s_texRetire`. Destruction must wait for **all** frame-slot fences (see `A5Q_VULKAN_RESOURCE_LIFETIME.md`). Sticky desc + A4n desc map clear on retire.
