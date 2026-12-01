# A7o — GPU Parameter Layout

## GLSL ↔ host

| Binding | GLSL block | Host GPU struct | Size |
|---|---|---|---|
| 1 | `uniform VSConst` | `NativeShader::GpuVertexUbo` | 160 |
| 2 | `uniform PSConst` | `NativeShader::GpuFragmentUbo` | 576 |
| 0 | `buffer XF` | sealed `float[]` (A7a) | 16 KiB slot |

## VSConst offsets

| Member | Offset |
|---|---|
| `proj` (`layout(row_major) mat4`) | 0 |
| `depthp` | 64 |
| `materials[4]` | 80 |
| `pixelOffset` | 144 |

## PSConst offsets

| Member | Offset |
|---|---|
| `colors[4]` | 0 |
| `konst[4]` | 64 |
| `alphaRef` | 128 |
| `texDim[8]` | 144 |
| `indScale[4]` | 272 |
| `indMtx[6]` | 336 |
| `zBias[2]` | 432 |
| `fogF` | 464 |
| `fogI` | 480 |
| `fogColor` | 496 |
| `fogRange[3]` | 512 |
| `depthParams` | 560 |

`ValidateGpuLayouts()` asserts these match legacy `VSConstants`/`PSConstants` packing (the prior UBO memcpy source). Dynamic offsets still align to 256 (`minUniformBufferOffsetAlignment` path already used by A4n/A5l).
