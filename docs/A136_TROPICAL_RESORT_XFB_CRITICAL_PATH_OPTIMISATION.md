# A136 — Tropical Resort XFB critical path: early draw submit

## Problem

After A135, unique XFB/s remained ~15–16. Remaining measured costs:

| Stage | Inclusive / role |
|---|---|
| `nestDecodeMs` (~5.8–6.0 ms/XFB) | Inclusive DlCall wall ≈ nested `RunCommands` (mostly BP/XF/draw handlers, not address/dispatch overhead) |
| A124 `drawFlushMs` (~3.6–4.0 ms/XFB) | CPU blocked on draw fence at Present — GPU finishing ~2400 draws submitted only then |
| midFlush | **0** before A136 — GPU idle during nestDecode/CPU draw record |

Critical path: GX serial decode (incl. nest DL) → record all draws → Present wait for GPU.

## Diagnosis

1. `nestDecode` exclusive wrapper (PhysPtr / CallDisplayList) is << 0.2 ms/XFB; DlCall ≈ nestDecode.
2. Nested work is dominated by BP/draw handlers already under A133–A134 — DL caching not justified.
3. `drawFlush` is almost entirely **GPU wait**, not flush CPU prep. A124 fence-before-present stays required.
4. With `midFlush=0`, the GPU never starts until Present — nestDecode cannot overlap GPU.

## Optimisation (default ON)

`SCR_A136_EARLY_DRAW_SUBMIT` (opt-out `=0`), chunk `SCR_A136_EARLY_DRAW_CHUNK` (default **512**):

1. After every N recorded draws, `EarlySubmitRotate`: EndCB → QueueSubmit(fence) → **no wait** → advance `s_frameIdx`.
2. Keep shared XF ring + descriptor pool (in-flight CBs still bind them).
3. Next slot’s `EnsureFrameRecording` waits only if that slot is still busy (`earlyDrawRotateWaitNs`).
4. Geom-ring exhaustion uses the same non-blocking rotate when A136 is on.
5. A124 Present still joins on the **final** draw fence before Acquire/SubmitPresent.
6. Same-queue order: earlier early-submits complete before a later fence signals.

### Correctness invariant

- A124 draw-fence-before-present-submit preserved.
- A135 present-wait defer preserved.
- No present of unfinished XFB; no reset of in-flight present CB.
- XF/desc not reset on early rotate; Xf/Desc exhaustion still waits before shared reset.
- Shutdown `DeviceWaitIdle` unchanged.

## Matched outdoor (RTX 3080, A135 on)

| Metric | baseline early=0 | after early=1 |
|---|---:|---:|
| unique_xfb r1/r2/r3 | 15.2 / 14.9 / 15.6 | 16.5 / 16.9 / 16.9 |
| host present ms | ~10.6–12.3 | ~5.4–6.5 |
| drawFlushMs / present | ~3.6–3.7 | ~2.2–2.6 |
| early submits | 0 | ~3100–3350 |
| rotateWaitMs | 0 | ~3–4 total (negligible) |
| nestDecode | ~6.0 ms/xfb | unchanged class |
| DEVICE_LOST | none | none |

Softlocks: intermittent A100 (discarded runs redone). Not treated as A136 root cause.

## Tests / builds

- `scr_a136_*`; regression **252** OK; Linux + MinGW; Wine OK.
- Win Vulkan / iGPU: **UNVERIFIED**.

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
SCR_A136_RUN=1 tools/a136_tr1_bench.sh baseline   # EARLY_DRAW_SUBMIT=0
SCR_A136_RUN=1 tools/a136_tr1_bench.sh after
tools/a136_tr1_bench.sh compare
```

Evidence: `out/a136_repro/`, `out/perf_60fps_tropical/a136/`.

## Next (A137)

unique_xfb ~17 ≠ 60. Largest remaining serial CPU: **topDecode / nestDecode / BP handlers**.
drawFlush residual ~2.3 ms/XFB still present. Prefer exclusive BP/decode path next; not descriptors.
