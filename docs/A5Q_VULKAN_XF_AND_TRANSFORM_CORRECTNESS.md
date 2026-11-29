# A5q — XF and transform correctness

## History

- **A4g:** single mutable XF SSBO overwritten while earlier draws in the same CB still referenced it → vertex explosion. Fixed with a versioned XF ring (16 KiB slots).
- **A4n:** GPU payload `0x680` floats (D3D parity); slot stride remains 16 KiB.
- **A5n:** CPU-shadow dirty-range reject + full `memcmp` confirm; generation bumped in `MarkXfDirtyRange`. Does not hash on the hot path.
- **A5k:** mandatory non-empty `Render_Flush` before indexed-XF mutation (pending draws reference live XF).

## Current model (audited on A5p tip)

| Item | Behaviour |
|---|---|
| Slot identity | `s_xfBindOffset` into `s_xfBuf` ring |
| Lifetime | New slot on content change; prior draws keep prior offsets in descriptors |
| Dedup | A5n exact memcmp vs `s_xfLastCpu` (not the live mapped ring) |
| Sticky desc | Key includes `xfOff`; new XF offset ⇒ new sticky miss |
| CB reset | `s_xfUploaded` / last hashes cleared on drain; sticky invalidated |

## Required invariant

A later XF mutation must not change matrix bytes consumed by an earlier recorded draw. The ring + per-draw bind offset preserves this when uploads always advance (or reuse only after exact content match for the **same** generation/payload).

## A5q status

No separate XF lifetime bug proven yet for the “missing object / wrong transform” symptoms after the texture content-hash fix. Indexed-XF ordering (A5k flush) remains mandatory. Further XF RCA continues if transforms remain wrong after texture correction with the unoptimised baseline.

Regression coverage: generation/reuse model in `scr_a5q_vulkan_render_state_test`.
