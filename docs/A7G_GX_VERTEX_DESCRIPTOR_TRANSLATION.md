# A7g — GX Vertex Descriptor → Native Layout

## Boundary

```
GX CP VCD/VAT → GX_ComputeLayout(VertexLayout)
  → VertexLoader_Decode → HostVertex bytes (A7b seal)
  → NativeVertex::FromGxVertexLayout / FromHostComponents
  → Intern → GfxDrawBatch.nativeVertexLayout
  → VkGx_Draw (no g_gx / VCD / VAT)
```

## What is translated

| GX source | Host result |
|---|---|
| VCD presence (pos/nrm/col/tex/mtx) | `Layout.attribMask` + per-attr `present` |
| VAT component formats / shifts | Absorbed by loader → fixed `HostFormat` |
| Indexed vs direct | Loader expands; layout presence identical |
| Endianness | Loader BE→host LE; layout does not encode guest endian |

## Failures

- Missing position channel → translation fails
- Unsupported GX component format codes → fail (no silent substitute)

## Remaining GX-shaped adapters

`VertexLayout` (gx_state.h) and `VSKey.components` remain compatibility inputs. D3D11 still uses the historical fixed `HostVertex` input layout without the A7g IR.
