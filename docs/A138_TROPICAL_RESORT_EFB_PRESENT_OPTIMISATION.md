# A138 — Tropical Resort: PresentXfb / EFB-present critical-path optimisation

## Problem

After A137 (TEV OnBP fast path), outdoor unique XFB/s ≈ **16.7**. A104-copy
`xfbMs` ≈ **4.3–5.4 ms/XFB** still sits on the serial path. Exclusive Present
stage timers (A138 instrumentation, outdoor ~3009 presents, A136/A135/A137 ON,
`SCR_A138_EFB_PRESENT_OPT=0`):

| Stage | Exclusive ms/XFB | Notes |
|---|---:|---|
| `PresentXfb` total (`xfbMs`) | ~5.3–6.0 | Inclusive of draw-fence |
| Draw-fence (`drawFlushMs`) | ~2.4–2.9 | A124 join; A136 already reduced |
| Acquire (`acqMs`) | ~0.019–0.022 | inFlight wait + WSI caps every present |
| Present CB record (`recMs`) | ~0.014–0.017 | clear + blit + **opaque-alpha** + barriers |
| SubmitPresent (`subMs`) | ~0.062–0.070 | queue submit + present |
| EFB→tex (`texMs`) | ~0.27–0.32 | Off PresentXfb critical path |
| Guest EFB→XFB pixel copy | n/a | Host presents EFB blit; no CPU pixel path |

Outdoor swapchain always selects `compositeAlpha=OPAQUE (0x1)`. The full-screen
opaque-alpha pass (A7x) forces A=1 for non-OPAQUE compositors; under OPAQUE it is
redundant with the letterbox clear (`alpha=1`) already done before blit.

`PresentXfb` ≠ guest EFB-copy BP (`0x52`): guest copy semantics stay in NativeBP /
renderer; Present blits the live EFB colour image to the swapchain.

## Optimisation (default ON)

`SCR_A138_EFB_PRESENT_OPT` (opt-out `=0`):

1. **OPAQUE opaque-alpha skip** — when composite is OPAQUE and diag≠corner-markers,
   skip `RecordOpaqueAlpha`; if overlay also off, barrier
   `TRANSFER_DST → PRESENT_SRC` directly (no COLOR_ATTACHMENT round-trip).
2. **Acquire inFlight GetFenceStatus** — same fast path as A135 WaitLastSubmit
   (dependency preserved; `WaitForFences` only when not yet signaled).
3. **Stable-window WSI caps skip** — skip
   `vkGetPhysicalDeviceSurfaceCapabilitiesKHR` when client size matches extent and
   no resize flag; poll every 64 presents for NVIDIA+KWin stale-extent.

### Correctness invariant

- Non-OPAQUE composites still record opaque-alpha.
- Overlay / A7z corner markers still use COLOR_ATTACHMENT path.
- A124 draw-fence-before-present-submit unchanged.
- A135 deferred present-end wait unchanged.
- A136 early draw submit unchanged.
- Letterbox clear + EFB blit regions / filter unchanged.
- inFlight fence still observed before acquire reuse.
- Periodic WSI caps poll retains resize correctness.

## Matched outdoor (RTX 3080, A135–A137 ON)

| Metric | baseline A138=0 | after A138=1 |
|---|---:|---:|
| unique_xfb r1/r2/r3 | 16.9 / 16.2 / 16.5 | 16.9 / 16.5 / 16.9 |
| unique_xfb avg | **16.5** | **16.8** (noise; not a throughput win) |
| host present ms | ~6.0–6.6 | ~5.5–6.6 |
| `recMs` total (~3009) | ~41–53 | **~31** (−25% record) |
| opaqueSkip / opaqueRec | 0 / ~3009 | **~3009 / 0** |
| acqReady / waits | 0 / ~3009 | **~3009 / ~3009** (100% already-ready) |
| syncSkip / syncCaps | 0 / ~3010 | **~2962 / 48** |
| `xfbMs`/XFB | ~5.3–6.0 | ~5.5–5.9 (flat) |
| `drawFlushMs`/XFB | ~2.4–2.9 | ~2.3–2.8 (A136 retained) |
| DEVICE_LOST | none | none |

Excluded softlock: first `baseline_r2` (A100-stall); redone → unique_xfb 16.2.

### Diagnosis

Acquire+record+submit exclusive CPU is only **~0.1 ms/XFB**. Opaque-alpha skip
removes real work (`opaqueRec→0`, `recMs −25%`) but cannot move unique XFB/s while
`drawFlushMs` (~2.5 ms) and nestDecode/topDecode dominate the frame budget.

## Tests / builds

- `scr_a138_efb_present_opt_test`, `scr_a138_defaults_on_test`
- Regression: **256** (A137’s 254 + 2)
- Linux + MinGW; Wine A138 tests OK
- Win Vulkan / iGPU: **UNVERIFIED**

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
SCR_A138_RUN=1 tools/a138_tr1_bench.sh baseline   # EFB_PRESENT_OPT=0
SCR_A138_RUN=1 tools/a138_tr1_bench.sh after
tools/a138_tr1_bench.sh compare
```

Evidence: `out/a138_repro/`, `out/perf_60fps_tropical/a138/`.

## Next (A139)

unique_xfb still ≪ 60. Present exclusive CPU is small; next serial targets are
**drawFlush / A124 fence overlap** and **nestDecode BP flush + draw handlers**.
Do not return to TEV OnBP or further Present opaque-alpha micro-opts without new
evidence.
