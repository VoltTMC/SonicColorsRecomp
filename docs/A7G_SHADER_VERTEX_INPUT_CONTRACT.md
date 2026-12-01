# A7g — Shader ↔ Vertex Input Contract

## Matching

`NativeVertex::MatchesShader(layout, NativeShader::Program)`:

- Layout schema must be HostVertex (`schemaVersion == 1`, correct stride)
- Every bit in `Program.vs.attribMask` must be present in `layout.attribMask`
- Extra layout attributes are allowed; missing shader-required attributes fail

SealMaterial records `vertLayoutMatchFails` when a sealed layout disagrees with the interned shader IR (draw still proceeds only if historical keys matched — fail is counted for diagnostics).

## Pipeline identity

`PipeKey` includes `layout` (interned pointer) and `layoutHash` (accelerator). Unequal layouts cannot share a Vulkan pipeline even if hashes collide.

## Separation

| Identity | Owner |
|---|---|
| Shader program | `NativeShader::Program` (A7f) |
| Vertex layout | `NativeVertex::Layout` (A7g) |
| Vertex/index bytes | A7b geom slots |
| Per-draw constants | A7d material slot |

Vulkan derives `VkVertexInput*` from `NativeVertex::Layout` only — not from GX VCD/VAT registers.
