# A7h — Vertex Stream Ownership

## Arena

A7b ping-pong slots now store `std::vector<uint8_t> vertBytes` sized `layout.stride * vertCount`, plus indices.

After `SealGeom`:

- `batch.verts` → packed bytes in the slot
- `batch.vertStride` → `layout.stride`
- `batch.nativeVertexLayout` → interned layout

Source `HostVertex` scratch may be cleared immediately after seal. Sync `VkGx_Draw` copies packed bytes into the VB ring during submit.

## Copies

One pack from HostVertex → arena (replaces the previous raw HostVertex memcpy). Measured as `a7hInMiB` / `a7hOutMiB`. Packing typically **reduces** sealed/uploaded bytes vs full `HostVertex`.
