# A7h — Native Vertex Stream

**Date:** 2026-12-01  
**Tip:** extends A7g (`2c55c9f`)

## Flow

```
VertexLoader_Decode → HostVertex[] (compat / D3D)
  → SealGeom: NativeVertex::FromHostComponents → Intern
  → PackFromHostVertices → packed bytes in A7b arena
  → VkGx_Draw binds layout.stride + VI from NativeVertex::Layout
```

## Packed representation

`schemaVersion = 2`. Attributes are tightly packed (4-byte aligned). Only attributes required by the presence mask are stored, plus **position** and **matrix indices** (always — VS transform).

GLSL VS inputs are declared only for attributes present in `attribMask` (stable locations 0…14).

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| ~35s unopt @ 901 XFB | `a7hPack=72743`, `a7hInMiB=87.55`, `a7hOutMiB=22.25` (~3.9× smaller sealed/upload), `a7hPackFail=0`; `a7gUnique=8`; `unsup=0` |
| Units | `scr_a7h_native_vertex_stream_test` + A7a–A7g PASS (Linux + Wine) |

Packing reduces sealed vertex bytes vs full `HostVertex`; extra CPU pack cost is the HostVertex→packed copy (replaces prior HostVertex memcpy). No FPS speedup claimed. A5q outdoor visual sign-off still open. D3D11 unchanged.
