# A7e — Native EFB Operations

**Date:** 2026-12-01  
**Scope:** Move non-XFB EFB→texture copies behind `NativeRender_CopyEfb`. Keep existing Vulkan copy/resolve algorithms, A5q retirement, and A7c EFB-backed texture identity.

## Before / after

```
Before:
  DoEFBCopy → decode BP ctl/src/size/dest → GfxEfbCopyRequest
            → VkGx_CopyEfbToTexture (hashes PhysPtr(destAddr) inside finishMeta)

After:
  DoEFBCopy → decode BP → NativeEfbCopyRequest
            → Hash64(PhysPtr(dest), ramSize) at GX boundary
            → NativeRender_CopyEfb → seal → GfxEfbCopyRequest (+ fingerprint)
            → VkGx_CopyEfbToTexture uses sealed ramHash (no PhysPtr on copy path)
```

## Request fields

| Field | Meaning |
|---|---|
| `sx,sy,sw,sh` | Source EFB rectangle (GX pixels) |
| `destKey` | Opaque host cache key (historically guest EA bits) |
| `fmt` / `intensity` / `depthSrc` / `half` | Conversion / scale / source |
| `gxFrame` | Frame stamp for freshness |
| `ramHash` / `ramSize` / `hasRamFingerprint` | Guest dest fingerprint sealed at boundary |

## Guest vs host

- **Guest semantics:** copy trigger, dest EA identity, format, copy-clear, CI/TLUT interplay via later texture binds.
- **Host/Vulkan details:** image layouts, blit/resolve, deferred destroy, inline vs sync copy budget.

## Retained dependency

`VkGx_LookupEfbCopy` may still fingerprint guest RAM when checking cross-frame freshness (cache invalidation). That is outside the sealed *copy operation* path; documented in ownership doc. Copy execution itself prefers sealed fingerprints.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| 35s unopt @ 1201 XFB | `a7eEfb=18044/18044` (= `efbCopy=18044`), `a7eFail=…/0/…` |
| Units | `scr_a7e_efb_facade_test` PASS (Linux + Wine MinGW) |

No speedup claimed; facade adds seal/fingerprint at the boundary only.

## Tests

`scr_a7e_efb_facade_test` — seal immutability, resource keys, rectangles/formats, A7c EFB identity, invalid fail-safe.
