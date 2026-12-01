# A7e — Native XFB Presentation

**Date:** 2026-12-01  
**Scope:** Move XFB present behind `NativeRender_PresentXfb`. Guest VI timing / XFB pacing unchanged. Host swapchain remains VkGx-owned.

## Guest vs host

| Concern | Owner |
|---|---|
| VI interrupts, XFB address selection, present cadence | Guest / GX compatibility (`DoEFBCopy` toXFB branch, VI HLE) |
| EFB → swapchain blit, acquire/submit/present, resize | Host `VkGx_PresentXfb` |
| Present rectangle | Sealed `NativeXfbPresentRequest` |

This title’s Vulkan XFB path **blits the host EFB attachment**; it does not upload guest XFB RAM. Therefore the host-owned input is the EFB image + sealed rect. No guest virtual address is passed to Vulkan.

## Before / after

```
Before:
  DoEFBCopy(toXFB) → VkGx_PresentXfb(sx,sy,sw,sh)

After:
  DoEFBCopy(toXFB) → NativeXfbPresentRequest → NativeRender_PresentXfb
                   → seal → VkGx_PresentXfb(from sealed)
```

## Request fields

`sx, sy, sw, sh` — EFB source rectangle in GX pixels (cropping / stride handled by existing blit).

## Non-goals

- No new frame scheduler  
- No change to guest VI pacing  
- No swapchain ownership move into NativeRender  

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| 35s unopt | `a7eXfb=1201/1201` (= frames presented), `a7eFail=…/…/0` |
| `--vk-smoke` | 60 clear frames on RTX 3080 |
| Units | `scr_a7e_xfb_facade_test` PASS (Linux + Wine MinGW) |

Guest VI pacing unchanged; no speedup claimed.

## Tests

`scr_a7e_xfb_facade_test` — sealed rect vs guest-buffer mutation, crop, invalid fail-safe, ordering vs clear, no Vk handles in request.
