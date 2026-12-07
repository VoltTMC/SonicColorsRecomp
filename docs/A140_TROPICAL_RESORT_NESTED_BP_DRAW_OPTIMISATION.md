# A140 — Tropical Resort: Nested BP Flush and Draw-Handler CPU Optimisation

## Problem

After A139 (chunk 256), outdoor unique XFB/s remains ≈ **16.5**. A124
`drawFlushMs` fell ~71%, but `topDecode` ≈ **18–19 ms/XFB** still caps throughput.

### Exclusive nested baseline (`out/a140_repro/profile_r1`, n=3009)

| Stage | ms/XFB | Notes |
|---|---:|---|
| `topDecode` (incl nest) | ~18.4 | Critical path |
| `nestDecode` | ~6.8 | Inside topDecode — do not add |
| cat Draw | ~3.92 | Nested draw decode/expand |
| `bpFlushMs` | ~2.54 | Non-empty Flush in `GX_ApplyBpWord` |
| A5k prep / submit / body | ~1.70 / ~3.67 / ~5.39 | All Flush origins |
| A124 `drawFlushMs` | ~0.75 | Already reduced by A139 |

Hottest BP Flush attribution: **0xE2** (~0.74 ms/XFB), then 0xE3 / 0x41.
Flush ≈ per-batch seal+submit after draws; TEV color BP is the common first
post-draw pending Flush. Draw and Flush are **serial** on the GX thread inside
`nestDecode` — do not add 2.54 + 3.92 as independent removable budget without
that nesting.

## Selected optimisation (default ON)

`SCR_A140_NESTED_CPU_OPT`:

1. **Sticky `InputSnapshot`** — reuse when VAT, `VertexLayout`, CP array
   base/stride, and XF mat-index A/B are unchanged across consecutive
   `Render_Draw` calls.
2. **Sticky Flush prep** — reuse material snap, pipeline snap, tex binds,
   viewport/scissor, and VS constants when NativeBP material/pipe gens, A140
   tex gen, XF gen, and BP 0x20/0x21/0x59 match. Always re-run
   `FillPSConstants` (TEV 0xE0–0xE7 / konst / alpha / ind). RAM tex sticky
   requires `VkGx_TexCacheValid`; EFB maps force full prep. Tex gen bumps on
   TX_INVALTAGS, TLUT, TX BP 0x80–0xBB / 0x30–0x3F, and EFB→tex copy.
3. **`ExpandGxPrimitive`** — reserve index capacity; null-`skip` fast path for
   common triangle prims (equivalent indices).

### Correctness invariant

- Required Flushes still run when pending geometry exists before a BP change.
- Immediate BP / NativeBP generations / A105 TX inval / A133–A134 / A137 TEV
  OnBP / A130 XF dirty-patch unchanged.
- A124 final draw-fence-before-present, A135 defer, A136 early submit (chunk
  **256**), A138/A139 unchanged.
- Opt-out: `SCR_A140_NESTED_CPU_OPT=0`.

## Matched outdoor (RTX 3080)

Valid after runs (opt=1, n=3009): unique_xfb late-5 avg **16.52 / 16.66 / 16.66**.

Valid baseline (opt=0): `baseline_r3` unique late-5 **16.58**; `baseline_r2`
**14.92** (slower / noisier). Softlocked/incomplete baselines discarded
(`baseline_r1`, `baseline_r5`; `profile_r1` on `d01610d` remains the Phase One
reproduce ≈ **16.5**).

| Metric | baseline (opt=0, r3) | after avg (opt=1) |
|---|---:|---:|
| unique_xfb (late) | ~16.6 | **~16.6** (no throughput win) |
| `topDecode` ms/XFB | ~18.6 | ~18.4 |
| `nestDecode` ms/XFB | ~6.9 | ~7.0 |
| cat Draw ms/XFB | ~3.9 | ~4.0 |
| `bpFlushMs` /XFB | ~2.52 | ~2.48 |
| A5k prepMs /XFB | ~1.68 | ~1.68 |
| InputSnapshot sticky | — | **~95.9% hit** |
| Flush prep sticky | — | **~16.7% hit** |
| DEVICE_LOST | none | none |

### Diagnosis

Sticky InputSnapshot hits hard but does not move unique XFB/s — vertex
**decode** and Flush **SubmitDraw** remain the nested serial cost. Flush prep
sticky helps only ~17% of non-empty flushes (XF/TX identity churn). Next work
must attack decode / seal-submit exclusive CPU, not Present/TEV/chunk.

## Tests / builds

- `scr_a140_nested_cpu_opt_test`, `scr_a140_defaults_on_test`
- Regression: **260** (A139’s 258 + 2)
- Linux + MinGW; Wine OK for `scr_a140_*`
- Win Vulkan / iGPU: **UNVERIFIED**
- Softlock: intermittent (discard incomplete runs)

## Reproduction

```bash
cmake --build --preset linux-clang --target SonicColorsRecomp
SCR_A140_RUN=1 tools/a140_tr1_bench.sh baseline   # NESTED_CPU_OPT=0
SCR_A140_RUN=1 tools/a140_tr1_bench.sh after      # default ON
tools/a140_tr1_bench.sh compare
```

Evidence: `out/a140_repro/`, `out/perf_60fps_tropical/a140/`.

## Next (A141)

Vertex decode + Flush SubmitDraw / seal exclusive CPU inside nestDecode
(~3.9 + ~3.7 ms/XFB class) — not Present, not TEV OnBP, not early-chunk tuning.
