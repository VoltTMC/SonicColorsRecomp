# A7f — Native Shader IR

**Date:** 2026-12-01  
**Tip:** extends A7e (`cd10bf4`)

## Structure

`runtime/render/native_shader_ir.h` — backend-independent host IR:

| Type | Role |
|---|---|
| `VertexProgram` | Attrib mask, colour channels, texgens (typed) |
| `PixelProgram` | TEV stages, ind stages, swaps, alpha/fog/ztex |
| `TevStage` | Fully decoded combine / order / ind / konst selectors |
| `Program` | Immutable VS+PS identity (no `Vk*` handles) |

## Identity

- Equality: `memcmp` on canonical `Program`
- Hash: FNV-1a accelerator only; `Intern` scans on collision
- Sharing: `NativeShader::Intern` returns stable `const Program*`

## Separation

- Per-draw `VSConstants` / `PSConstants` remain on `GfxDrawBatch` (A7d)
- Shader **program** identity is `Program`; parameters stay independent when IR is shared

## Migrated path

Vulkan GLSL generation (`GenerateVertexGlsl` / `GeneratePixelGlsl`) consumes native IR only. GX keys remain the A7d adapter; `FromGxKeys` is the bridge.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| 35s unopt @ 1201 XFB | `a7fIr=207964`, `a7fHit/miss=207903/61`, `a7fUnique=61`, `a7fFail=0`; `unsup=0` |
| Units | `scr_a7f_native_shader_ir_test` + A7a–A7e PASS (Linux + Wine) |

No speedup claimed. A5q outdoor visual sign-off still open. `a7fUnique` (61) can be below `a7dShaderIds` (94) when unused GX key bits collapse in the typed IR.
