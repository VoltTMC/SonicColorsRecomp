# A7n — GX Texture Decoding at the Compatibility Boundary

## Where decoding runs

| Stage | Location | Guest memory? |
|---|---|---|
| Size / hash / TLUT fingerprint | `FlushVulkan` (`renderer.cpp`) | Yes — boundary only |
| Block untile + format expand | `NativeTexture::DecodeLevelRgba8` → `GXTex_Decode` | Input bytes from boundary |
| Destination | A7c host pixel cache via `NativeRender_PrepareTexDecode` | No (host writable) |
| Vulkan `UploadTex` | Staging ← host RGBA8 / `NativeTexture::Upload` | No |

Vulkan does **not** call `GXTex_Decode`, interpret `GXTexFmt`, or `PhysPtr` texture RAM.

## Formats (decoder coverage)

Implemented in `runtime/gx/texture_decode.cpp` (oracle for A7n tests):

| `GXTexFmt` | Notes |
|---|---|
| I4 / I8 / IA4 / IA8 | Intensity → RGBA |
| RGB565 / RGB5A3 / RGBA8 | Colour; RGB5A3 dual alpha/opaque encodings |
| C4 / C8 / C14X2 | Indexed; TLUT IA8/565/5A3; palette in content hash |
| CMPR | DXT1-like 8×8 with 4×4 sub-blocks |

Sonic Colors uses this set through normal GX TEX loads; unsupported `fmt` values paint magenta in the decoder and are not submitted as partial Vulkan images when `DecodeLevelRgba8` fails validation.

## Palette / mipmaps

- CI content hash mixes guest texels **and** TLUT bytes + `tlutFmt` (A5q).
- Mip count follows TEX_MODE0 min-filter + MODE1 max LOD; each level is decoded and listed in `Upload.levels`.
- Palette changes change `contentHash` → distinct `ContentIdentity` → no stale host/Vk cache hits.
