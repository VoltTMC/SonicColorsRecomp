# A7h — Vertex Packing and Conversion

## Responsibilities

| Stage | Owner |
|---|---|
| GX VCD/VAT decode | Compatibility (`GX_ComputeLayout`) |
| Guest → HostVertex | `VertexLoader_Decode` (endian, formats, indexed expand) |
| HostVertex → packed stream | `NativeVertex::PackFromHostVertices` |
| Vulkan VI | `GetOrCreatePipe` from `NativeVertex::Layout` |

## Formats

Host packed formats remain the loader outputs: `F32x3`, `F32x2`, `Unorm8x4`, `U32x3`. GX integer/float source formats are converted before packing.

## Failures

Null source, zero stride, attribute OOB, and size overflow fail the seal (`vertPackFails` / `geomSealFails`). No approximate substitute.

## D3D11

Continues to upload `HostVertex` from Flush scratch. Packing is Vulkan / NativeRender only.
