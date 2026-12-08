# A186 — Present vs DX11 (~0.05 ms)

## Finding (A182 ledger, a2g PROF)

- `presentWaitMs` cumulative **0.0** on A136-present (safe chain; wait overlapped).
- `drawFlushMs` still large (GPU draw-fence join) — **not** the same as DX11 Present
  wall, and A141 already showed Present does not explain the guest unique gap.

## Decision

Present is **proven off the unique-limiting path** for mid/heavy unique_xfb.
No further Present chase for unique60. Keep A124/A135/A136 defaults.

Optional polish (non-unique): leave as-is unless a future ledger shows
`presentWait` returning on the guest critical path.

## A4A comparison

| | DX11 A4A | Vulkan now |
|--|----------|------------|
| Present wall | ~0.05 ms | presentWait **~0**; host present_calls line ~4 ms includes non-wait work / accounting |
| Unique limiter | nest/Flush | nest BP/DL + guest gap (not Present wait) |
