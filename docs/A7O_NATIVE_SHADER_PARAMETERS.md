# A7o — Native Shader Parameters

**Baseline:** A7n `39cba03`  
**Code:** `runtime/render/native_shader_parameters.*`

## Blocks

| Host type | Role |
|---|---|
| `NativeShader::VertexParams` | Projection, depth scale/flips, channel materials, pixel offset |
| `NativeShader::FragmentParams` | TEV colours/konst, alpha refs, tex sizes, ind matrices, fog, depth |
| `NativeShader::Parameters` | Immutable per-draw snapshot (`schemaVersion=1`) |

Shader **identity** remains `VSKey`/`PSKey` / `NativeShader::Program` (A7d/A7f). Parameters are **values** only — changing fog or tex dims must not create a new SPIR-V variant.

## XF

Sealed host `xfmem` floats (A7a) remain the lighting/matrix SSBO source. GLSL still reads `buffer XF { float xf[]; }`. A7o does not restructure XF into typed light structs; Vulkan never reads mutable `g_gx.xfmem`.

## Packet

`NativeDrawPacket` carries `shaderParams` (+ `hasShaderParams`). It does **not** retain `VSConstants`/`PSConstants` as the execution representation.

## Measured (RTX 3080, ~901 XFB)

| Counter | Value |
|---|---|
| `a7oParamSeal` | 68419 |
| `a7oParamMiB` | 48.55 |
| `unsup` | 0 |

Serialize path matches legacy UBO bytes (unit-tested). No FPS claim.
