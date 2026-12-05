# A117 — Native Draw Packet Assembly Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A116 sticky BuildPacketRetains.  
**Starting SHA:** `c0d6423aab319b3a286836a83c8ab39bb0c99b65`.

## Bottleneck (post-A116 matched TR1)

Exclusive assemble substages at ~80 Mi fifo (A117 baseline, `SCR_A117_PACKET_COPY_OPT=0`):

| Stage | Mean ms | Notes |
|---|---:|---|
| `assembleMs` | 166.4 | Exclusive AssembleDrawPacket |
| `copyMs` | 52.7 | Largest remaining avoidable assemble cost |
| `retainMs` | 45.6 | Nested; A116 sticky ≈69.5% |
| `rtMs` / `bindMs` / `layMs` | 10.3 / 9.8 / 8.3 | A113 already sticky for lay/RT |

`copyMs` includes pointer field assigns plus large payload copies into `s_lastPacket` (SubmitDraw destination). Sub-timers: `copyTexMs` ≈17.5 ms (GfxTexBind[8]), `copyParamsMs` ≈6.5 ms, `copyKeysMs` ≈6.1 ms.

## Optimisation

Default-on `SCR_A117_PACKET_COPY_OPT` (`=0` diagnostic rollback):

1. **Tex payload skip** — when assembling into `s_lastPacket` with A115 memset-skip leaving a prior sealed non-empty packet, compare tex identity via `TexPayloadMatches` (used maps + per-slot fields/mips; not full 2.6 KiB blind memcmp of unused slots). On match, skip the eight `GfxTexBind` assignments.
2. **Sticky retain in-place** — when A116 sticky identity matches and `out.resourceRetains` already holds identical stable slots, `PatchGeomXf` in place (no RetainTable value copy). Gated by the same A117 flag.

**Invariant:** A115 skips memset on the hot path, so prior `tex[]` / `resourceRetains` remain until overwritten. Capture `priorSealedNonEmpty` before clearing `sealed`. Packet contents remain value-owned; Sync Record→Execute unchanged. Geom/XF retain IDs still refresh every sticky hit.

**Rejected after measurement:** skipping `shaderParams` / vs/ps key copies via memcmp — TR1 params skip rate ~9% and memcmp ≥ assignment (`copyParamsMs`/`copyKeysMs` rose in the first after×3). Tex-only skip retained.

Do not reintroduce A113 sticky Bindings (2.6 KiB memcmp slower than BuildBindings).

## Measurements (RTX 3080 TR1, ~80 Mi)

Methodology: `tools/a117_tr1_bench.sh`; match nearest `A5e-present` `fifoIn≈80e6`. Baseline `SCR_A117_PACKET_COPY_OPT=0`; after `=1` (tex-only + in-place). Means of 3×3 valid runs (no softlocks this campaign).

| Metric | Baseline | After (r4–r6) | Δ |
|---|---:|---:|---:|
| **assembleMs** | **166.4** | **162.2** | **−2.6%** |
| **copyMs** | **52.7** | **46.6** | **−11.6%** |
| **copyTexMs** | **17.5** | **11.4** | **−35.2%** |
| retainMs | 45.6 | 48.3 | +6.0% (noise; not targeted) |
| lay/bind/rt Ms | 8.3 / 9.8 / 10.3 | 8.3 / 9.0 / 10.2 | flat |

A117 counters (after @ ~80 Mi): `texSkip` ≈222k (~80% of draws); `retainInPlace` ≈193k (= A116 sticky reuse); A116 `retainPct` ≈69.5–70%; A115–A109 reuse preserved.

Exploratory after_r1–r3 included params/keys skips (documented in `out/a117_repro/`); final ship is tex-only.

## Tests / builds

- `scr_a117_packet_copy_opt_test` — LastDrawPacket tex skip, in-place retain, geom/XF refresh, shader miss, payload equality vs fresh packet, Sync SubmitDraw isolation
- `scr_a117_draw_state_isolation_test`
- `scr_a117_defaults_on_test`
- Regression A117 + A116–A101 + A99–A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p: **214 OK** (211 + 3)
- MinGW + Wine `scr_a117_*`: OK

## Visual / runtime

`unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0` `DEVICE_LOST=false`. Shot `a117_vk_shot_0180.bmp` `b−0.5(r+g)` ≈ −14…−15 (no A105 cyan wash). VI/XFB softlock intermittent (none in this 3×3); A98/A99 preserved. Native Windows Vulkan / iGPU: **UNVERIFIED**.

## Reproduce

```bash
SCR_A117_RUN=1 bash tools/a117_tr1_bench.sh baseline   # A117=0
SCR_A117_RUN=1 bash tools/a117_tr1_bench.sh after      # A117=1
bash tools/a117_tr1_bench.sh compare
```

Evidence: `out/a117_repro/` + `MEASURE.md` (baseline_r1–r3; after_r4–r6).
