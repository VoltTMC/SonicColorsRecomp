# A116 — Native Draw Packet Assembly Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A115 sealed-input geom/draw-cmd/assemble fast path.  
**Starting SHA:** `ad89021dc6f5559790201cacea6f8c3eff71fba6`.

## Objective

Cut remaining exclusive CPU in `AssembleDrawPacket` / resource retention after A115 without changing Sync Record→Execute, packet schema, or fence lifetime.

## Post-A115 exclusive assemble/retain profile (matched ~80 Mi, RTX 3080)

Fresh baseline with `SCR_A116_RETAIN_REUSE=0` (A115–A109 on):

| Stage | Mean ms | Nesting |
|---|---:|---|
| **assembleMs** | **150.8** | Exclusive AssembleDrawPacket (outside submitSeal) |
|  `retainMs` | **59.2** | Exclusive BuildPacketRetains (~39% of assemble) |
|  `copyMs` | 23.0 | Packet field / Parameters / tex copies |
|  `rtMs` | ~10.5 | A113 sticky SealPrimary |
|  `bindMs` | ~9.7 | Always BuildBindings (A113 rejected sticky binds) |
|  `layMs` | ~8.8 | A113 sticky Layout |
| `submitSealMs` | 295.9 | SealDrawBatch only |
| `sealMatMs` | ~111 | Left alone (A114 residual) |

A113 already sticky-reuses Layout/RT. Retains still rebuilt every draw because geom/XF arena pointers flip under A7r Sync — but layout/draw/pipeline/shader/bindings/RT identity holds for ~70% of consecutive draws.

## Selected optimisation — sticky retain table (`SCR_A116_RETAIN_REUSE`)

**Candidate B (resource retention):** when stable packet identity matches the previous sealed retain table, **value-copy** that table and **patch only** `GeomVerts` / `GeomIndices` / `XfSnapshot` slots.

Stable identity (hit path — no MixId/hash):

- `layout*`, `draw*`, `pipeline*`, `shader*`, `resourceLayout*`, `renderTarget*` (+ RT generation)
- `hasShaderParams`, `vertCount` (ShaderParams retain MixId uses vertCount)
- XF presence flag
- Sealed `NativeResource::Bindings` via **memcmp** (336 B; cheaper than per-tex MixId)

Miss path: full `BuildPacketRetains` + capture sticky (slot indices for geom/XF).

Not selected: residual `sealMatMs` (~109 ms) — separate material slice; sticky Bindings for BuildBindings (A113 already measured slower); incomplete generation caches.

## Exact redundant work removed

On sticky hit (~69.5% of retains @ TR1):

- Skip ~10–20 `CurrentGeneration` / `NextGeneration` map ops for stable kinds
- Skip tex/sampler MixId + Push loop
- Skip RT/attachment Push + ValidateRetains walk
- Still update geom/XF retain ids (Sync arena / XF snap lifetime)

Packet retain tables remain **value copies** — mutating one packet cannot corrupt sticky source or earlier packets.

## Identity / lifetime guarantees

- Different `Layout*` / `Command*` / `Pipeline*` / `Program*` / bindings / RT generation → sticky miss → full rebuild
- Geom/XF always patched on hit (pointers may flip every Sync draw)
- Tex/sampler identity is part of Bindings memcmp; content/hash change forces miss
- Color/Depth attachment handles reused only when `Target*` + generation match (Invalidate on RT recreate → miss)
- FenceEpochModel / QueueRetire / Sync Execute unchanged
- No second packet format; no deferred Vulkan; no borrowed mutable guest pointers

## Matched RTX 3080 results (3×3 means)

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| **assembleMs** | **150.8** | **137.4** | **−8.9%** |
| **retainMs** | **59.2** | **50.0** | **−15.5%** |
| retain sticky | 0 | **≈69.5%** | |
| submitSealMs | 295.9 | 281.3 | −4.9% |
| A115/A113/A111/A110/A109 | preserved | preserved | |

Evidence: `out/a116_repro/` + `MEASURE.md` (baseline_r1/r2/r5; after_r4/r5/r6).

## Tests / builds

- `scr_a116_retain_reuse_test` — sticky hit, shader miss, geom reseal, packet isolation
- `scr_a116_draw_state_isolation_test` — consecutive SubmitDraw retain/param isolation
- `scr_a116_defaults_on_test`
- Regression A116 + A115–A101 + A99–A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p: **211 OK**
- MinGW + Wine `scr_a116_*`: OK

## Visual / platform

- Shot 0180 `b−rg` ≈ −31…−33 (A105 cyan absent)
- A81 path unchanged; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0`
- VI/XFB softlock intermittent (honest; A98/A99 preserved)
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Remaining bottlenecks

1. Sync `execMs` / present wait (~800 ms+)
2. Residual `sealMatMs` (~105–110 ms)
3. Residual `retainMs` (~50 ms) — miss path + geom/XF patch + table copy
4. `copyMs` (~21 ms) — Parameters / tex field copies
5. Residual `sealPipeMs` (~82 ms)

## Flag

`SCR_A116_RETAIN_REUSE` — default **on** (`!= "0"`). Set `=0` for post-A115 baseline retain rebuilds.
