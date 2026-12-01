# A7n — Native Texture Representation

**Baseline:** A7m `a43073a`  
**Code:** `runtime/render/native_texture.*`, `GfxTexBind.nativeUpload`, `NativeRender_PrepareTexDecode` / `FinishTexDecode`

## Types

| Type | Role |
|---|---|
| `NativeTexture::HostPixelFormat` | Upload pixel format (`Rgba8Unorm` today) |
| `NativeTexture::ContentIdentity` | Image content id: `imageKey`, `contentHash`, dims, levels, `isIndexed` |
| `NativeTexture::Level` | Per-mip `width`/`height`/`rowPitchBytes` + host `pixels` |
| `NativeTexture::Upload` | Sealed multi-level upload description |

No GX register structs, guest VAs, or `Vk*` handles. Sampler identity remains on `GfxTexBind` (A7c) and is independent of `ContentIdentity`.

## Equality

- `ContentIdentity` / `Upload` compare exact fields (including pixel pointers for `Upload`).
- `MixContentId` is a map lookup accelerator only; hits always confirm with field equality (A5q / A7c collision policy).

## Ownership

`Upload.level[].pixels` point into the A7c shared `HostTexPixels` cache. Lifetime matches sealed draws / Sync submission (same as A7c). GPU `VkImage` lifetime remains A5q fence-safe retirement inside `VkGx`.
