# A114 — Native Material Slot Optimisation

**Status:** shipped on `main` (default-on).  
**Predecessor:** A113 sticky assemble Layout/RT; residual `sealMatMs` ~205 ms with A112 IR already cheap.

## Objective

Cut remaining SealMaterial CPU cost in slot matching, HostShaderIdentity lookup, and state application — without a parallel material system or weakening A102/A110–A112 generations.

## Post-A113 material sealing breakdown (matched ~80 Mi, RTX 3080)

Baseline with A114 off (`SCR_A114_MAT_SLOT_FAST=0`), exclusive substages inside `sealMatMs` ≈205 ms:

| Stage | Mean ms | Role |
|---|---:|---|
| `idMs` | **106.2** | Hash + `unordered_map` HostShaderIdentity + full snap `operator==` |
| `slotFillMs` | 33.9 | Slot write (vs/ps/raster + keys) |
| `paramMs` | 17.2 | A112 sticky FromLegacyConstants |
| `matchMs` | 13.9 | 2-slot `ParamsMatchSlot` |
| `applyMs` | 12.9 | Full `ApplyMaterialSlot` mirror |
| `irMs` | 6.2 | A112 Program reuse |
| **sealMatMs** | **205.3** | Inclusive SealMaterial |
| `submitSealMs` | 467.5 | SealDrawBatch |
| `retainMs` | 59.9 | BuildPacketRetains (geom/XF arena flip; not material-slot dominated) |

Dominant waste: identity map traffic on consecutive draws that share the same sealed `MaterialSnapshot` (`matShare` ≈100%, yet every miss re-hashed/looked up). Full Apply also re-copied snap/vs/ps/viewport already owned by Flush’s batch.

## Material identity dependencies (audit)

Three identities remain distinct:

1. **Shader program** — interned `NativeShader::Program*` (A90/A112 on `HostShaderIdentity`).
2. **Material parameters** — `VSConstants`/`PSConstants` → `NativeShader::Parameters` (A112 sticky).
3. **Resources** — texture/sampler binds + generations (AssembleDrawPacket / retains; unchanged by A114).

Slot match still requires complete semantic equality where applicable:

- `MaterialSnapshot` (A102/NativeBP material gen + XF reg gen inputs upstream)
- VS/PS constant blobs
- Raster/pipelineSnap fields in the material slot
- Derived params (A110: implied by vs/ps when Flush omits `hasShaderParams`)
- KeysMatchIdentity for sealed HostShaderIdentity

A114 does **not** collapse these into a pointer-only compare. Sticky identity reuse is gated on `s_stickyShaderId->snap == snap` (full snapshot equality). Prune clears sticky if the identity is erased.

## Selected optimisation — `SCR_A114_MAT_SLOT_FAST` (default-on)

1. **Sticky HostShaderIdentity** — when the previous miss’s snap equals the current sealed snap, skip Hash + map (+ collision walk). Counter: `matIdStickyReuse`.
2. **Params-only Apply** — after `ParamsMatchSlot` (already-sealed) or after filling the slot from the batch (miss), write only `shaderParams` / `nativeShader` / key flags. Flush already owns snap/vs/ps/viewport/pipeline. Counter: `matSlotPartialApply`.
3. **vs/ps-first `ParamsMatchSlot`** — high-churn constants first; `MaterialSnapshot` usually matches while constants differ (fewer full snap compares on misses).
4. **Skip `GxKeysFromSnapshot`** on miss fill when Flush already sealed keys on the batch.

No new material cache; same 2-slot arena. A112 Program/param reuse, A110 matAlready, A102 snapshot reuse unchanged.

## Generation / invalidation

- Sticky identity invalidated when snap differs, on `NativeRender_ResetStats`, and when Prune removes the sticky pointer.
- Parameter/raster/shader changes still miss `ParamsMatchSlot` and reseal.
- Texture/sampler identity lives outside SealMaterial (retain/bindings); A114 does not reuse stale resource refs.
- Generation wraparound cannot sticky-reuse a freed identity (pointer cleared on prune).
- Earlier draw packets keep value-copied params/Program; Sync Record→Execute unchanged.

## Resource retention

`retainMs` ≈60 ms is dominated by per-draw geom/XF pointer retention under A7r Sync (2-slot arenas flip every draw). Material slot work is not the driver. Retention/lifetime/fence epoch unchanged.

## Matched RTX 3080 results (3×3 means)

| Metric | Baseline | After | Δ |
|---|---:|---:|---:|
| sealMatMs | 205.3 | 107.7 | **−47.5%** |
| idMs | 106.2 | 20.8 | **−80.4%** |
| applyMs | 12.9 | 6.5 | **−49.6%** |
| submitSealMs | 467.5 | 370.4 | **−20.8%** |
| idSticky | 0 | ~228.6k / ~278k draws | |
| assembleMs / retainMs | 160.5 / 59.9 | 160.4 / 58.7 | A113 preserved |
| A110 / A111 / A109 / A112 | 9.6 / 88.7 / 66.4 / 100% IR | preserved | |

Evidence: `out/a114_repro/` + `MEASURE.md` (after_r1/r3/r4; after_r2 softlock excluded).

## Tests / builds

- `scr_a114_mat_slot_fast_test` — partial Apply, matAlready, sticky identity, param/shader changes
- `scr_a114_draw_state_isolation_test` — consecutive seals / SubmitDraw isolation
- `scr_a114_defaults_on_test`
- Regression A114–A101 / A99–A97 / A94–A87 / A81 / A83–A86 / A7f–A7j / A5g–A5p (**223 OK**)
- MinGW + Wine A114 tests OK (`out-windows/scr_a114_*.exe`)

## Visual / platform

- Shot 0180 `b−rg` ≈ −31 (no A105 cyan)
- A81 path unchanged
- A100 VI/XFB softlock intermittent (honest; A98/A99 preserved)
- Native Windows Vulkan / iGPU: **UNVERIFIED**

## Remaining bottlenecks

1. `submitExecMs` / Vulkan Sync (~830 ms)
2. Residual `sealMatMs` (~108 ms) — slotFill + param + match still material
3. `asmRetainMs` (~60 ms)
4. `sealPipeMs` residual (~117 ms)
5. Flush `prepMs` outside SubmitDraw
