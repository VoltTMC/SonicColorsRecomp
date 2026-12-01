# A7j — Native Index Representation

## Host type

After GX primitive expansion, every Vulkan draw uses **host-endian `uint32_t` indices** (`NativeDraw::IndexType::U32`).

- No guest endianness remains in the sealed stream (indices are generated on the host).
- `U16` is reserved in the enum but not emitted; batch flush limit (~60k verts) could allow U16 later as an opt, not part of A7j.
- Non-indexed draws are unused: even GX “direct” attribute modes still produce host index lists.

## Ownership

Indices seal into the A7b ping-pong `GeomSlot::indices` (`vector<uint32_t>`). `NativeDraw::Command` records `indexCount` / `indexByteSize` / `firstIndex`; buffer bytes stay in the arena.

Seal validates every index `< vertexCount`. Failure clears geom pointers and aborts submission.

## Copy cost

Indices were already host U32 before A7j. Seal still memcpy’s into the arena (ownership). A7j adds validation + metadata — no recompression or second full-size conversion.
