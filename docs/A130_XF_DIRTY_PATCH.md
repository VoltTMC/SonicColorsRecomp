# A130 — XF shadow dirty-range patch (disabled 2026-12-22)

> **Disabled by the 2026-12-22 audit.** A batch dropped after sealing but before its XF upload
> (missing IR, shader compile failure, other early returns) lost its dirty range, so the patched
> shadow no longer matched the GPU slot and dedup could reuse a slot with stale matrices. The
> shadow is now always copied in full; `SCR_A130_XF_DIRTY_PATCH` is ignored. Cost: the second
> full XF memcpy per upload is back (Vulkan only). Re-enabling it needs the shadow invalidated
> whenever a dirty batch is dropped before upload. See docs/AUDIT_2026-12-22.md.

## Problem

Post-A128 outdoor Tropical Resort: `xfMs` ≈ 900–940 ms of `drawMs` ≈ 4 s, dominated by
`memcpyMs` ≈ 700 ms. Each XF ring upload did **two** full 0x680-float memcpys
(`xfmem → GPU slot` and `xfmem → s_xfLastCpu`). Dirty ranges average ~590 B
(`memcmpMiB/memcmpN`), so the second full shadow copy is mostly redundant.

## Change

`SCR_A130_XF_DIRTY_PATCH` (default ON, opt-out `=0`):

- GPU slot still always `memcpy` from authoritative `xfmem` (never patched from shadow).
- When A5n dirty metadata is valid and a prior shadow exists (`s_xfUploaded`, same floatN),
  refresh `s_xfLastCpu` via dirty-range patch only.
- Ambiguous `0/0` dirty or first upload of a ring epoch → full shadow refresh (safe).

## Correctness

- GPU snapshot identity unchanged vs A5n/A123.
- Dedup shadow stays coherent under the same complete-mark contract as A5n dirty-range
  compare (`fullFb=0` on TR outdoor).
- Opt-out restores dual full memcpy.

## Tests

- `scr_a130_xf_dirty_patch_test` — patch vs full host-byte model; prior-slot retention; defaults
- `scr_a130_defaults_on_test`
- Full regression list under `out/a130_repro/regression_targets.txt`

## Evidence

`out/a130_repro/` — matched RTX 3080 baseline (`SCR_A130_XF_DIRTY_PATCH=0`) vs after (default).

Outdoor (discard softlock baseline_r3): memcpyMs 582→400 (−31%); xfMs 792→602 (−23%);
hostCopyMiB −45%; drawMs −4%; unique_xfb ~16 (noise). patchUp ≈ 1.5M / fullShadow ≈ 3k.
