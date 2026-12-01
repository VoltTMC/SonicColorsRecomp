# A7m — Native EFB Cache Identity

## `NativeEfbCopyLookup`

| Field | Role |
|---|---|
| `destKey` | Opaque cache key (historically EA bits) |
| `gxFrame` | Frame for same-frame fast path; `~0u` skips freshness |
| `ramHash` / `ramSize` | Boundary-captured dest-RAM fingerprint |
| `hasRamFingerprint` | Whether fingerprint is valid |

## Cache entry (Vulkan)

Stores `ramHash`, `ramSize`, `hashedFrame` from the sealed A7e copy request. No guest VA retained.

## Equality

`NativeEfb_FreshnessHit`: exact `ramHash` + `ramSize` match. Hash is an accelerator; size mismatch cannot false-hit.
