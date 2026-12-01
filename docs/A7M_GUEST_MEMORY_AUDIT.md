# A7m — Guest-Memory Dependencies After EFB Freshness Migration

## Resolved in Vulkan draw / EFB lookup

| Former dependency | Status |
|---|---|
| `LookupEfbCopyLocked` → `PhysPtr` + hash | **Removed** — sealed `NativeEfbCopyLookup` |
| `CopyEfbToTexture` finishMeta `PhysPtr` fallback | **Removed** — requires boundary fingerprint |

## Remaining (intentional compatibility-boundary)

| Site | Class |
|---|---|
| FlushVulkan texture bind: `Hash64(PhysPtr(addr), metaRamSize)` before Lookup | Boundary capture for freshness |
| FlushVulkan EFB copy: `Hash64(PhysPtr(destAddr), ramSize)` into A7e request | Boundary capture at copy time |
| CPU texture decode from guest texels | Compatibility front-end (A7c seals host pixels) |
| FIFO / DL / BP decode | Compatibility front-end |

Vulkan draw execution (`VkGx_DrawPacket`) and EFB lookup no longer dereference guest RAM.
