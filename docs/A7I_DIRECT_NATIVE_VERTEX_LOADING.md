# A7i — Direct Native Vertex Loading

**Date:** 2026-12-01  
**Tip:** extends A7h (`efbddb4`)

## Flow

```
GX VCD/VAT + guest vertex bytes
  → VertexLoader_DecodePacked (shared GX fetch/convert, PackedSink)
  → bytes written into A7b pending geom write slot (NativeRender_GeomAppendPacked)
  → SealGeom adopts reservation (indices copy only; no HostVertex[])
  → VkGx_Draw binds layout.stride
```

D3D11 continues: `VertexLoader_Decode` → `HostVertex[]` (unchanged).

## Key APIs

| API | Role |
|---|---|
| `VertexLoader_DecodePacked` | GX → packed `NativeVertex::Layout` bytes |
| `NativeRender_GeomAppendPacked` | Reserve/append into pending A7b slot |
| `NativeRender_GeomAbandonPending` | Rollback incomplete reservation |
| `PackFromHostVertices` | A7h/oracle / non-direct SealGeom path |

## Ownership

Pending packed verts live in `s_geom[s_geomWrite % 2]` before seal. SealGeom detects the pending match, copies indices only, commits the slot, and increments `s_geomWrite`. Failed decode/append abandons the reservation so partial geometry cannot submit.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| ~35s unopt @ 901 XFB | `a7hPack=0` `a7iSeal=70621` `a7iOutMiB=19.01` `a7iAvoidMiB=74.28` `a7iFail=0` |
| Units | A7a–A7i PASS (Linux + Wine) |

See [`A7I_VERTEX_CONVERSION_PERFORMANCE.md`](A7I_VERTEX_CONVERSION_PERFORMANCE.md). A5q outdoor visual sign-off remains open.
