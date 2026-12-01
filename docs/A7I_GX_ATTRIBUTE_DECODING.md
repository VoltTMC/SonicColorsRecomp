# A7i — GX Attribute Decoding

## Shared path

`vertex_loader.cpp` keeps one GX decode loop (`DecodeInto`) used by:

- **HostSink** → `HostVertex` (D3D11 / A7h oracle)
- **PackedSink** → offsets from `NativeVertex::Layout` (Vulkan A7i)

Fetch, endianness, component scales, colour formats, NBT, matrix defaults, indexed vs direct, and skip-index behaviour are identical. Only the write target differs.

## Responsibilities

| Layer | Owns |
|---|---|
| Compatibility (`VertexLoader_*`) | VCD/VAT interpretation, guest reads, conversion |
| `NativeVertex::Layout` | Packed offsets, stride, formats, identity |
| A7b arena | Lifetime after seal; pending append before seal |
| Vulkan | Bind stride + VI from sealed layout (no GX / no guest VA) |

## Defaults

- Missing colours: HostVertex writes `0xFFFFFFFF`; packed omits colour attrs when absent from the mask.
- Matrix indices: always packed (VS transform); defaults from XF `MATINDEX_A/B` when not in the stream.
- Position Z: 0 when GX supplies XY only.
