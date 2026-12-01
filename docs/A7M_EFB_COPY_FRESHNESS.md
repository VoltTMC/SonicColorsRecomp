# A7m — EFB Copy Freshness

**Date:** 2026-12-01  
**Tip:** extends A7l (`7dca799`)

## Problem

`VkGx_LookupEfbCopy` re-hashed guest dest RAM via `PhysPtr(destAddr)` on cross-frame lookups to detect CPU texture overwrites (A4i / D3D `ramHash` parity). That made the Vulkan backend reach into guest memory.

## Solution

| Stage | Responsibility |
|---|---|
| EFB copy (A7e) | Boundary seals `ramHash`/`ramSize` into `NativeEfbCopyRequest` |
| Texture Flush | `VkGx_QueryEfbCopyMeta` → boundary `Hash64(PhysPtr,…)` → `NativeEfbCopyLookup` |
| Vulkan lookup | Compare sealed fingerprints only (`NativeEfb_FreshnessHit`) |

Same-frame hits skip hashing. Cross-frame without a stored fingerprint misses (CPU decode).

## Evidence (RTX 3080, ~35s unopt @ 901 XFB)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 clear frames |
| Lookups | `a7mEfbLook=124062/124062/0` (attempts/hits/misses) |
| Freshness | `a7mFresh=same62031/fp0/mis0/nofp0` (this smoke stayed same-frame) |
| EFB copies | `efbCopy=13543`; `unsup=0` |
| Units | A7a–A7m PASS (Linux + Wine) |

No FPS claim vs A7l. Guest RAM hashing moved to the Flush boundary only; Vulkan lookup has no `PhysPtr`. A5q outdoor visual sign-off remains open.
