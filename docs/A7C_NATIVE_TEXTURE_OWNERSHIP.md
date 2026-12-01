# A7c — Native Texture Ownership

**Baseline:** A7b `2c731de`  
**Scope:** Host ownership of sealed draw texture **pixel payloads** and **image identity**. Sync submission unchanged. A5q content-hash / isCI / deferred destroy preserved in `VkGx`.

## Audit summary

| Stage | Owner | Guest pointer? |
|---|---|---|
| GX BP / TMEM / guest RAM | Compatibility front-end | Yes (decode input) |
| `GXTex_Decode` → `s_vkTexMip` | FlushVulkan scratch | Transient host |
| `GfxTexBind.rgba` pre-A7c | Pointed at scratch | Unsafe after Flush reuse |
| `contentHash` + `key` (incl. isCI) | Value on bind (A5q) | No |
| EFB-copy path | `efbCopyAddr` → `VkGx` EFB cache | No rgba |
| Cache-hit skip decode | Identity only (`rgba=null`) | No |
| `VkGx` `s_texCache` VkImage | Vulkan backend | No (GPU resource) |

## Contract

After `NativeRender_SealDrawBatch`:

- If decode produced RGBA: pointers retarget to a **shared host pixel cache** keyed by `(key, contentHash)`. First seal copies; later seals with the same identity **share** (no per-draw full-image copy).
- If EFB or identity-only: `rgba`/`mipRgba` cleared or left null; identity fields sealed as values.
- Sealed draws never depend on guest texture memory or Flush `s_vkTexMip` remaining valid.
- `VkImage` / views / retirement remain entirely in `VkGx` (A5q fence-aware). NativeRender does not create Vulkan objects.

## What A7c does not change

GX decode formats, TLUT semantics, Sync submit, descriptor layout, EFB copy GPU path, launcher anisotropy (still applied in `GetOrCreateSampler` from sealed filter flags + `g_config`).

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| 35s unopt @ 1201 XFB | `a7cTexMap=177957`, `a7cTexPix=214`, `a7cTexShare=177743`, `a7cTexFail=0`, `a7cTexEnt=214` |
| VK tex cache | `texCacheHit/hashMiss=177740/146` (A5q path intact) |
| Units | `scr_a7a` / `scr_a7b` / `scr_a7c_texture_ownership_test` PASS (Linux + Wine MinGW) |

No FPS speedup claimed. Share ratio shows most seals reuse host pixels. A5q outdoor visual sign-off remains open.
