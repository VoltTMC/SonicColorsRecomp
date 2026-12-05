# A115 — Native Draw Sealing Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A114 sticky HostShaderIdentity / params-only Apply.  
**Starting SHA:** `7b330c10834dedc31ed7e7c2113f7ea5138c14e5`.

## Objective

Cut remaining exclusive CPU in native draw sealing/assembly after A114 without changing execution order, immutable draw state, resource ownership, or Vulkan Sync Record→Execute semantics.

## Post-A114 exclusive breakdown (matched ~80 Mi, RTX 3080)

Fresh baseline with `SCR_A115_SEAL_OPT=0` (A114–A109 stack on):

| Stage | Mean ms | Notes |
|---|---:|---|
| `sealPipeMs` | **118.2** | A111 sticky ~88.7%; residual Hash/eq on every sticky hit |
| `sealMatMs` | **109.7** | A114 residual (slotFill/param/match) — left alone |
| `assembleMs` | **161.9** | Outside `submitSealMs`; A113 Layout/RT sticky intact |
| `sealGeomMs` | **60.5** | Packed A7i path still re-Interned layout every seal |
| `retainMs` | **60.4** | Arena flip / retain table — not selected |
| `sealXfMs` | **17.6** | A109 ~66.4% — not selected |
| SealDrawCommand / SealTex | untimed residual inside `submitSealMs` | Full `ValidateU32Indices` scan + Command Intern |
| **submitSealMs** | **375.3** | Inclusive SealDrawBatch |
| `execMs` | **842.7** | Sync Execute (separate) |

Preserved reuse: A112 IR 100%, A110 mat ~9.6%, A111 pipe ~88.7%, A109 XF ~66.4%, A113 lay/rt, A114 idSticky.

## Selected optimisation — Option 2+adjacent sealed-input fast path

**One vertical slice:** eliminate redundant work on inputs Flush/A7i already sealed, gated by default-on `SCR_A115_SEAL_OPT`.

| Change | Redundant work removed | Identity preserved |
|---|---|---|
| **Geom layout reuse** | Skip `FromHostComponents`+`Intern` when `batch.nativeVertexLayout` already set | Same interned `Layout*` |
| **Trusted index skip** | Skip `ValidateU32Indices` full scan for ExpandGx arena indices (`indicesTrusted`) | HostVertex / non-arena paths still validate |
| **Sticky DrawCommand** | Reuse interned `NativeDraw::Command*` when topo/counts/stride/layout* match | Full command identity on miss |
| **Assemble memset skip** | Skip ~5 KiB `memset` of `NativeDrawPacket`; fields assigned; empty packets still zeroed | Same packet schema |
| **StickyPipe layout\*** | Skip `NativeVertex::Hash`/`operator==` when interned `Layout*` pointers match | Full layout compare on pointer mismatch; snap/shader/topo/RT unchanged |

Not selected (evidence): residual `sealMatMs` (~109 ms) needs a separate material-parameter slice; `retainMs` is ownership cost under A7r Sync; manufacturing another incomplete cache rejected.

## Exact identity / invalidation

- Layout reuse requires an already-interned `nativeVertexLayout` pointer (Flush/pending).
- `indicesTrusted` only for ExpandGx → geom arena seals; HostVertex packing clears the flag.
- Sticky DrawCommand invalidated when topology, index/vert counts, stride, or layout* change; cleared on `NativeRender_ResetStats`.
- StickyPipe still requires full `pipelineSnap` equality, shader pointer, topology, and RT formats; layout* short-circuit is pointer-identity only.
- Packet retains, generations, fence retirement, and Sync Execute unchanged.
- No second packet/geometry format; no deferred Vulkan.

## Matched RTX 3080 results (3×3 means)

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| **submitSealMs** | **375.3** | **294.7** | **−21.5%** |
| sealGeomMs | 60.5 | 15.9 | **−73.7%** |
| sealPipeMs | 118.2 | 85.5 | **−27.7%** |
| assembleMs | 161.9 | 151.9 | −6.2% |
| sealMatMs | 109.7 | 108.9 | ≈0 (A114 preserved) |
| retainMs / sealXfMs / execMs | 60.4 / 17.6 / 842.7 | 62.0 / 17.5 / 837.6 | ≈flat |

A115 after counters: layout reuse 100%, drawCmd sticky **82.4%**, memset skip 100%, idxSkip ≈49k/window.

Evidence: `out/a115_repro/` + `MEASURE.md` (matched after_r2/r3/r5; after_r1 softlock / after_r4 window-fail excluded).

## Tests / builds

- `scr_a115_seal_opt_test` — layout reuse, sticky command, trusted indices, memset skip, pipe layout* path
- `scr_a115_draw_state_isolation_test` — consecutive seals / SubmitDraw isolation
- `scr_a115_defaults_on_test`
- Regression A115 + A114–A101 + A99–A97 + A94–A87 + A81 + A83–A86 + A7f–A7j + A5g–A5p: **205 OK**
- MinGW + Wine `scr_a115_*`: OK

## Visual / platform

- Shot 0180 `b−rg` ≈ −31…−33 (A105 cyan absent)
- A81 path unchanged; `unsup=0` `a7tAttMiss=0` `a87GxFb=0` `a87IrSkip=0` `compatApply=0`
- A109–A114 reuse rates unchanged at match window
- VI/XFB softlock intermittent (honest; A98/A99 preserved)
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Remaining bottlenecks

1. Sync `execMs` / present wait (~830 ms+)
2. Residual `sealMatMs` (~109 ms) — slotFill/param/match
3. Residual `sealPipeMs` (~85 ms) — snap equality + sticky misses (~11%)
4. `retainMs` (~62 ms) — Sync arena ownership
5. `assembleMs` residual (~152 ms) — bindings/copy still material

## Flag

`SCR_A115_SEAL_OPT` — default **on** (`!= "0"`). Set `=0` for post-A114 baseline behaviour.
