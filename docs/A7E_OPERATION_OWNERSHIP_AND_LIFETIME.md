# A7e — Operation Ownership and Lifetime

**Date:** 2026-12-01

## Ownership model

| Operation | Sealed host object | Lifetime |
|---|---|---|
| Draw | `GfxDrawBatch` (A7a–A7d) | Geom/tex/XF/material slots until reuse; VK rings/images until fence |
| Clear | `NativeClearRequest` value | Sealed copy for execution; no retained images beyond EFB |
| EFB copy | `NativeEfbCopyRequest` | Source = live EFB images; dest = `EfbCopyCacheEntry` (A5q deferred destroy) |
| XFB present | `NativeXfbPresentRequest` | Source = EFB colour; dest = swapchain image for that present |

## Rules

1. Capture mutable GX/BP/VI parameters **once** at the compatibility boundary.  
2. Vulkan executes from sealed host values only (`NativeRender_*` → `VkGx_*`).  
3. No guest VA dereference on clear / EFB **copy** / XFB **present** paths when the facade supplies sealed data.  
4. A5q fence-safe image retirement unchanged.  
5. Sync submission architecture unchanged (no new queues/threads/reordering).

## Still GX-shaped / retained

| Item | Why retained |
|---|---|
| FIFO / BP / CP / XF decode | Guest wire semantics |
| `ClearEFB` / `DoEFBCopy` orchestration | Copy-clear ordering, toXFB vs tex |
| Guest dest EA → `destKey` | Texture-cache identity |
| `VkGx_LookupEfbCopy` guest RAM hash | Cross-frame CPU-texture invalidation (not part of sealed copy exec) |
| VI / XFB pacing | Guest-visible timing |
| D3D11 clear/EFB/XFB | Non-primary backend; not migrated |

## Lifetime sketch

```
GX thread: decode → seal request → NativeRender_* → VkGx record into frame CB
                                         │
                                         ▼
                              frame fence → A5q retire EFB-copy images / tex
Present: seal rect → blit EFB→swapchain → present; guest VI cadence unchanged
```

## Smoke counters (35s unopt, RTX 3080)

`a7eClear=1259/1259` `a7eEfb=18044/18044` `a7eXfb=1201/1201` `a7eFail=0/0/0` `unsup=0`; A7a–A7d seals continue; no DEVICE_LOST. Architectural change only — no performance claim.
