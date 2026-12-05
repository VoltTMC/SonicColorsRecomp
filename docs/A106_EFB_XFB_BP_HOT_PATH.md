# A106 — EFB/XFB BP hot-path: skip unused dest-RAM fingerprint Hash64

## Summary

Post-A105 TR1 profiling confirmed residual aggregate `bpMs` is still dominated by `bpOnBpMs` / register `0x52` work, with **XFB present GPU waits** the largest inclusive share and **EFB→tex dest-RAM `Hash64`** the largest *exclusive CPU* cost inside `DoEFBCopy` that is safe to remove for this workload.

A106 default-on `SCR_A106_EFB_DEST_HASH_SKIP` skips sealing a dest-RAM fingerprint at EFB→texture copy time. Cross-frame EFB cache lookups without a fingerprint miss safely (`NativeEfb_FreshnessHit` / `entryRamSize==0`). Same-frame and bind-path (`gxFrame==~0u`) hits are unchanged.

`SCR_A106_EFB_DEST_HASH_SKIP=0` restores legacy A7m Hash64 sealing for A/B.

## Starting point

- Parent: A105 (`8818f3c`) on `main` (corrected A5d HOT TX_INVAL packing).
- A104 already attributed `bpHandlerMs` ≈ Flush + OnBP; exclusive NativeBP work remains small after A103.
- Rejected experiment (still reverted): skipping the **second** `Render_Flush()` inside `DoEFBCopy` caused earlier soft-stall behaviour.

## Guest path for BP `0x52`

```
FIFO/typed BP word → GX_ApplyBpWord
  PrepareWord → Render_Flush → CommitReg → Render_OnBP(0x52)
    DoEFBCopy:
      Flush() again                    // MUST remain (rejected skip)
      if toXFB: NativeRender_PresentXfb  // EFB→swapchain; inclusive GPU waits
      else:     seal NativeEfbCopyRequest + NativeRender_CopyEfb
                // A106: optional skip of dest-RAM Hash64
      optional ClearEFB
```

### Semantic differences (not interchangeable)

| Operation | Guest effect | Host |
|---|---|---|
| EFB→XFB (`ctl` bit 14) | Present / VI scanout coupling | `PresentXfb` blit + frame end |
| EFB→tex | Texture cache identity at `destAddr` | GPU EFB copy + A7m freshness |
| TX_INVAL `0x66` | Invalidate texture units | A105 packing `0x66001000`/`0x66001100` |
| Second `Flush` in DoEFBCopy | Seal any geometry after Commit | Empty after ApplyBpWord flush often; still required for ordering |

## Why the previous second-flush skip was unsafe

ApplyBpWord already flushes before Commit/OnBP. DoEFBCopy flushes again before copy/present. Probes that skipped the second flush (broadly or non-XFB-only) produced earlier soft-stall behaviour and were fully reverted. A106 does **not** change flush behaviour: the second flush still runs even when the accumulator is empty.

The second flush protects post-Commit geometry and keeps copy/present ordered after the sealed draw CB contents. Empty flushes still clear vertex accum / abandon packed pending.

## Selected optimisation

**Skip dest-RAM `Hash64` at EFB→tex seal (default on).**

Measured post-A105 outdoor: `a7mFresh=same*/fp0/mis0/nofp0` — cross-frame fingerprint matches were **never** used; same-frame hits do not need a hash. Paying ~226 ms `hashMs` per ~80 Mi fifo window (~22k EFB→tex copies) was dead exclusive CPU work.

Correctness:

- Seal with `hasRamFingerprint=false`, `ramSize=0`.
- Cross-frame lookup → miss → CPU texture decode (safe; prevents stale EFB shadowing).
- Same-frame / bind-skip → still hit.
- XFB path unchanged (never hashed).
- A7m boundary rule preserved: Vulkan still never `PhysPtr`s guest RAM; fingerprint remains optional accelerator.

## Tests

- `scr_a106_efb_dest_hash_skip_test` — skip default; same-frame hit without fp; cross-frame miss; legacy fp path; size mismatch.
- `scr_a106_efb_xfb_semantics_test` — XFB vs EFB→tex; second Flush retained; freshness model.
- `scr_a106_defaults_on_test` — A106 skip default on; A104 XF skip still default on.

Linux regression (A106 + A105–A101 + A99/A98/A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p): **195/195 OK**.  
MinGW: app + A106/A105/A104 focused tests link OK. Wine: six focused exes OK.

## Matched RTX 3080 results

See `out/a106_repro/MEASURE.md`.

- **hashMs −100%** (226.5 → 0.0 ms) at matched ~80 Mi; `hashSkipPct=100%`
- `bpOnBpMs` mean **−2.2%** (−191 ms) — aligns with removed hash; XFB present waits still dominate
- No whole-game FPS claim
- Visual: Tropical Resort outdoor shots under `out/a106_repro/after/`; A105 cyan wash late20 gt25=0; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `compatApply=0`
- `--vk-smoke` OK

## Remaining bottlenecks

- XFB `PresentXfb` GPU draw-flush / present waits (`xfbMs` / `presentDrawFlushNs`) still dominate `bpOnBpMs`
- DoEFBCopy second empty `Flush` retained (not skipped)
- FIFO top-level decode remains large
- Intermittent guest VI/XFB softlock unresolved (A98/A99 preserved; report stalls honestly)
- Native Windows Vulkan and iGPU **UNVERIFIED**

## Evidence

- `out/a106_repro/MEASURE.md`
- `out/a106_repro/baseline_r{1,2,3}/`, `out/a106_repro/after_r{1,2,3}/`
- `out/a106_repro/vk_smoke.log`, `linux_test_results.txt`, `wine_tests.log`, `mingw_build.log`
