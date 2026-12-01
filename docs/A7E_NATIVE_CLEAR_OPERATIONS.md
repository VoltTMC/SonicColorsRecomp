# A7e — Native Clear Operations

**Date:** 2026-12-01  
**Scope:** Move EFB clears behind `NativeRender_Clear` with a sealed `NativeClearRequest`. No clear-algorithm rewrite; Sync submit unchanged.

## Before / after

```
Before:
  ClearEFB → read BP(0x40/41/4F/50/51) → VkGx_ClearEfb(scalars…)

After:
  ClearEFB → capture BP into NativeClearRequest → NativeRender_Clear
           → seal value copy → VkGx_ClearEfb(from sealed)
```

Vulkan never inspects `g_gx` / BP during clear execution. Parameters are host floats/bools/ints only.

## Request fields

| Field | Meaning |
|---|---|
| `x0,y0,x1,y1` | GX-pixel clear rectangle |
| `color[4]` | RGBA clear values |
| `depth` | Depth clear (0..1) |
| `clearColor` / `clearDepth` | Masks (from PE write enables + pixel format) |
| `clearStencil` / `stencil` | Reserved (unused by current PE path) |

## Ordering

`ClearEFB` still runs on the GX thread relative to `Flush` / EFB copy / XFB present. Facade does not reorder. Partial and full rectangles use the same path; empty masks are no-ops.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| 35s unopt @ 1201 XFB | `a7eClear=1259/1259`, `a7eFail=0/…` |
| Units | `scr_a7e_clear_facade_test` PASS (Linux + Wine MinGW) |

No speedup claimed vs pre-facade clears.

## Tests

`scr_a7e_clear_facade_test` — seal immutability, colour/depth/masks/rect, ordering vs draw seal, invalid fail-safe.
