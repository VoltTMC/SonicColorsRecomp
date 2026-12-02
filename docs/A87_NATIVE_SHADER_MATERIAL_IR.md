# A87 — Native Shader / Material IR (Vulkan)

## Status

**Shipped on `main`.** Sealed `NativeShader::Program` is mandatory for Vulkan shader compilation. Module-cache / sticky / pipeline identity uses `NativeShader::Hash(vs/ps)`, not raw `VSKey`/`PSKey` bytes. `SCR_A87_GX_SHADER_FALLBACK=1` restores diagnostic FromGxKeys inside Vulkan. A84–A86, A5l–A5p, A81, A5q CLOSED preserved. Win Vulkan **UNVERIFIED**.

## Previous path

```
BuildVSKey/BuildPSKey (GX BP/XF/TEV)
  → SealMaterial → FromGxKeys → Intern(Program)   [A7f]
  → NativeDrawPacket.shader + vsKey/psKey
  → Vulkan: hash VSKey/PSKey; if shader null → FromGxKeys again; Generate*Glsl(IR)
```

Vulkan still interpreted GX-shaped keys for cache identity and could re-translate them.

## Migrated family (vertical slice)

**Shader program identity + compilation authority** for the full TEV / texgen / KSEL / alpha-compare / fog / lighting IR already expressed by A7f:

- GX compatibility still builds `VSKey`/`PSKey` and lowers via `NativeShader::FromGxKeys` at **SealMaterial** only.
- Vulkan consumes sealed `packet.shader` only (default).
- Cache keys = `Hash(VertexProgram)` / `Hash(PixelProgram)`.
- `NativePipeline::Description.vsKeyHash/psKeyHash` carry those IR hashes.

TEV stage operands, texgen, konst selectors, alpha compare mode/logic, fog mode bits, and lighting channel controls are typed IR fields — not re-decoded from GX registers in Vulkan.

## Native IR

`runtime/render/native_shader_ir.h` — backend-independent:

| Field | Role |
|---|---|
| `Program.schemaVersion` | A87 identity versioning |
| `VertexProgram` | attribs, texgens, colour/alpha light channels |
| `PixelProgram` | TEV stages, ind, swap, alpha, fog, ztex |
| `TevStage` | order, combine, ind, konst selectors |
| `Hash(vs/ps/Program)` | module-cache / fingerprint accelerators |

No `Vk*` handles. Konst **values**, alpha **refs**, fog **params** remain `NativeShader::Parameters` (A7o).

## Direct / FIFO convergence

SDK Flush and FIFO/BP decode both populate the same canonical `VSKey`/`PSKey` → one `FromGxKeys` → equivalent `Program` (proven by `scr_a87_tev_direct_fifo_ir_equivalence_test`).

## Draw snapshot

`SealMaterial` interns immutable `Program*`. Later GX key mutation does not alter sealed IR or a previously assembled `NativeDrawPacket` (`scr_a87_draw_shader_snapshot_isolation_test`).

## GX removed from Vulkan (this slice)

| Removed / retired on default path | Still at GX boundary |
|---|---|
| `FromGxKeys` inside `GetOrCreateShaderModules` | `BuildVSKey` / `BuildPSKey` |
| `VSKey`/`PSKey` memcmp sticky compare | `SealMaterial` → `FromGxKeys` |
| Module-cache keyed by GX key bytes | Packet may still carry keys for debug |

## Remaining GX shader/material work

- Blend/depth/cull factors still mapped with GX-shaped enums in pipeline creation (not shader GLSL).
- `VSKey`/`PSKey` retained as the GX adapter until a future milestone lowers BP/TEV updates directly into IR.
- Texture/sampler bind state remains sealed host textures (A7c), not IR.

## Tests

`scr_a87_*` — semantics, TEV FIFO≡direct, stage lowering, texgen, KSEL, alpha, fog/lighting, fingerprint completeness, cache identity, snapshot isolation, Vulkan no-GX dependency.

## Runtime (RTX 3080)

Evidence under `out/a87_repro/` (`outdoor/`, `logs/`, `MEASURE.md`).

- Log: `A87: sealed NativeShader::Program required (default; no GX-key compile)`
- Overlay: `a87Ir=` / `a87GxFb=0` / `a87IrSkip=` (a7fFail population, not `unsup`)
- `--vk-smoke` 60 frames OK; TR1 `stg110` outdoor shots; content A81 black-rect 0
- `a7tAttMiss=0`; A86 `NATIVE_TRANSFORM=1` still logged

## Measurement

See `out/a87_repro/MEASURE.md`. No whole-game FPS claim from key-size alone.

Win Vulkan **UNVERIFIED**. A5q remains CLOSED.
