# A7n — Native Texture Upload Path

## Flow

1. Compatibility boundary fingerprints guest tex (+ TLUT) and builds `key` / `contentHash`.
2. If `VkGx_TexCacheValid(key, contentHash)` → identity-only bind (no decode/upload).
3. Else `NativeRender_PrepareTexDecode` → host mip storage (hit = reuse; miss = allocate).
4. Miss: `NativeTexture::DecodeLevelRgba8` into those mips; `FinishTexDecode` publishes `Upload`.
5. `NativeRender_SealDrawBatch` attaches `GfxTexBind.nativeUpload`.
6. `VkGx` `UploadTex` copies sealed host RGBA8 into staging → `VkImage` (`VK_FORMAT_R8G8B8A8_UNORM`).

## Vulkan responsibilities only

- Format selection (`R8G8B8A8_UNORM` for current uploads).
- Image / view creation, staging, barriers, copy, A5q retire of previous key entry.
- Sampler objects from sealed wrap/filter/LOD (A7c) + launcher anisotropy (A6f).

## Removed redundancy

Pre-A7n: decode into `s_vkTexMip` scratch → memcpy into `HostTexPixels` at seal.  
A7n: decode **directly** into `HostTexPixels`; seal retargets pointers / `nativeUpload` (no second full-image copy on the hot path).

## Sync

Upload remains synchronous on the existing frame command buffer. No decode workers, upload queues, or Sync/VI changes.

## Measured (RTX 3080, ~901 XFB, 2026-12-01)

| Counter | Value |
|---|---|
| `a7nDecPrep` | 6552 |
| `a7nDecHit/miss` | 6388 / 164 |
| `a7nDecFin` / `a7nDecFail` | 164 / 0 |
| `a7nUpNative` | 164 |
| `a7cTexPix` (seal memcpy) | **0** (direct decode into host cache) |
| `texUp` / `texCacheHit` | 167 / 6385 |
| `unsup` | 0 |

Do not claim FPS gains; the measurable win is eliminating the Flush→seal full-image host copy on the decode path (`a7cTexPix=0`).

## Remaining guest-memory / GX deps (honest)

| Item | Class |
|---|---|
| Content fingerprint (`Hash64` guest + TLUT) | Compatibility boundary (required for A5q) |
| `imageKey` historically packs addr/fmt bits | Boundary metadata; not dereferenced in VK |
| D3D11 GetTexture decode | Legacy backend |
| EFB/XFB PE/VI orchestration | Compatibility front-end (A7e/A7m) |
