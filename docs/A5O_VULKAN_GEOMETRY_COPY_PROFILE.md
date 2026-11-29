# A5o — Vulkan geometry copy profile

## Path

`GfxDrawBatch.verts/indices` → one `memcpy` each into the current frame’s host-visible coherent VB/IB bump rings (A5m size when enabled) → bind offsets → `DrawIndexed`.

No intermediate staging buffer.

## Exclusive counters

| Counter | Meaning |
|---|---|
| `geomVbCopyNs` / `geomIbCopyNs` | Exclusive VB / IB copy time |
| `geomVbBytes` / `geomIbBytes` | Bytes copied |
| `geomCopySmall` / `geomCopyLarge` | Payloads &lt; / ≥ 256 B |
| `geomMaxCopy` | Largest single VB or IB payload |
| `drawCopyNs` | Parent exclusive wall |

## Notes

- Soft-reclaim (A5m) is only exercised on VB/IB capacity overflow; title/TR1 with 32 MiB rings often never wrap.
- Destination is already GPU-compatible `HostVertex` / `uint32` indices — no format conversion in the copy.
- A5o geometry opt only changes the copy routine for large payloads; layout, offsets and ring ownership are unchanged.
