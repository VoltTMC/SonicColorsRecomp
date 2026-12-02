# A90 — Direct Native Shader Sealing

## Status

**Shipped on `main`.** Normal Flush→SealMaterial path captures a sealed `NativeShader::MaterialSnapshot` and lowers it with `FromMaterialSnapshot` → interned `NativeShader::Program`. The A87 GX key round-trip (`BuildVSKey` / `BuildPSKey` → `FromGxKeys`) is **removed** from production sealing. `FromGxKeys` remains a diagnostic/test oracle. `SCR_A87_GX_SHADER_FALLBACK=1` stays opt-in only. A89 cull, A88 blend/depth, A86–A81, A5l–A5p, A5q CLOSED preserved. Win Vulkan **UNVERIFIED**.

## A87 key-to-IR path (replaced on normal path)

```
live g_gx BP/XF → BuildVSKey / BuildPSKey → VSKey/PSKey on batch
  → SealMaterial → FromGxKeys(vs,ps) → Program → Intern
  → Vulkan compiles sealed Program (Hash(vs/ps))
```

## A90 normal path

```
live g_gx BP/XF → CaptureMaterialSnapshot → sealed MaterialSnapshot on batch
  → (optional) GxKeysFromSnapshot for legacy diagnostic packet fields only
  → SealMaterial → FromMaterialSnapshot(snap) → Program → Intern
  → Vulkan compiles sealed Program only
```

## Canonical semantic snapshot

`NativeShader::MaterialSnapshot` (schema 1) is backend-independent and value-copied onto the draw batch at Flush. Fields mirror the historical GX key packing so the A87 oracle stays byte-compatible:

| Area | Fields |
|---|---|
| Vertex | `components`, `numTexGens`, `dualTex`, `texMtxInfo[8]`, `postMtxInfo[8]`, `chan[4]`, `numColorChans` |
| Pixel / TEV | `numTevStages`, `psNumTexGens`, `numIndStages`, `colorComb[16]`, `alphaComb[16]`, `tevOrder[8]`, `tevInd[16]`, `ksel[8]`, `indOrder` |
| Alpha / fog / depth tex | `alphaFunc`, `zTexType`, `fogType`, `pixelFormat`, `dstAlphaEnable`, `perPixelDepth`, `texIsDepth` |
| Lifecycle | `schemaVersion`, `sealed` |

Snapshot is stable for the sealed draw; SealMaterial does not re-read mutable `g_gx`.

## Direct lowering

`FromMaterialSnapshot` is the sole production lowering into A87 `Program` / `VertexProgram` / `PixelProgram` (TEV, texgen, KSEL/swap, alpha compare, fog, lighting channels, ind stages). Validation rejects impossible stage counts (`fails++`). Canonical zero-padding + `Intern` / `Hash` unchanged from A87 — fingerprints stay compatible with existing module-cache identity (`Hash(vs)` / `Hash(ps)`).

`FromGxKeys` = `SnapshotFromGxKeys` + `FromMaterialSnapshot` (oracle only).

## Direct SDK / FIFO equivalence

SDK writes and FIFO/display-list BP/XF decode converge on the same registers; `CaptureMaterialSnapshot` reads those registers. Equivalent guest BP/XF words → identical snapshots → identical Programs (`scr_a90_direct_fifo_snapshot_equivalence_test`).

## Diagnostic fallback / unsupported

| Mechanism | Role |
|---|---|
| `SCR_A87_GX_SHADER_FALLBACK=1` | Vulkan may call `FromGxKeys` if sealed IR missing — diagnostic only; default off |
| Missing sealed IR (default) | Draw skipped / `a87IrSkip` (same population as A87) |
| Lowering failure | `shaderIrFails` / `NativeShader::Stats().fails` — not silent success |
| Legacy `VSKey`/`PSKey` on batch | Derived via `GxKeysFromSnapshot` for packet diagnostics; tests without snap use `SnapshotFromGxKeys` at seal |

## Final GX-boundary audit

| Location | Status |
|---|---|
| `BuildVSKey` / `BuildPSKey` | **Removed** (no functions; Flush uses `CaptureMaterialSnapshot`) |
| `SealMaterial` → `FromGxKeys` | **Removed**; uses `FromMaterialSnapshot` |
| `FromGxKeys` | Oracle / `SCR_A87_GX_SHADER_FALLBACK` only |
| Vulkan shader compile | Sealed `Program` only (A87); no BP / `g_gx` / Build*Key |
| A88/A91 blend/depth | Typed `StateSnapshot` at Flush; SealPipeline applies snapshot |
| A89/A91 cull | Typed `CullMode` in `StateSnapshot` at Flush |
| GX compat at Flush | Still translates guest BP/XF into material + pipeline snapshots |
| Mutable `g_gx` in Vulkan Draw | Not consulted for shader/pipeline identity |

Do **not** claim the renderer is GX-independent: compatibility translation remains at the Flush/seal boundary. Vulkan execution consumes sealed native IR only.

## Tests / evidence

- `scr_a90_*` (9): lowering, TEV oracle, texgen/KSEL/alpha/fog/light, fingerprint identity, SDK/FIFO snap equivalence, draw isolation, seal no-FromGxKeys, Vulkan no GX keys, diagnostic isolation.
- Regression: A89/A88/A87/A7f/A81/A83–A86/A5g–A5p — Linux OK; A5q CLOSED preserved.
- MinGW link + Wine: A90 + A87 isolation OK.
- RTX 3080: `--vk-smoke` 60 frames OK; TR1 outdoor ~55s `stg110` under `out/a90_repro/` (`unsup=0`, `a7tAttMiss=0`, `a87GxFb=0`, `a87IrSkip=0`, A81 black-rect 0/134). See `out/a90_repro/MEASURE.md`. No whole-game FPS claim. Native Windows Vulkan **UNVERIFIED**.
