# A7j — Native Draw Commands

**Date:** 2026-12-01  
**Tip:** extends A7i (`c0f2626`)

## Contract

`NativeDraw::Command` is the sealed, host-only description Vulkan uses for a draw:

- `Topology` — TriangleList / LineList / PointList (no GX prim enums)
- `IndexType` — U32 (sole type after boundary expansion)
- Index/vertex counts, first index, base vertex, instance counts
- Byte ranges into A7b-owned buffers
- Pointer to interned `NativeVertex::Layout`

Attached to `GfxDrawBatch::nativeDraw` during `NativeRender_SealDrawBatch` after geom seal.

## Flow

```
GX prim (0..7) → NativeDraw::ExpandGxPrimitive → U32 indices + list topology
  → A7i packed verts + A7b index seal
  → SealDrawCommand → Intern(Command)
  → VkGx_Draw reads nativeDraw (topo, index type, DrawIndexed params)
```

D3D11 still expands indices in `Render_Draw` and binds HostVertex; it does not require `nativeDraw`.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| ~35s unopt @ 901 XFB | `a7jCmd=70751` `a7jUnique=130` `a7jIdxMiB=4.42` `a7jIdxFail=0` `a7jTopo=70751/0/0`; `a7hPack=0`; `a7iSeal=70751`; `unsup=0` |
| Units | A7a–A7j PASS (Linux + Wine) |

Index seal bytes match A7b (`a7jIdxMiB == a7bIdxMiB`); no extra index recompression. No FPS claim. A5q outdoor visual sign-off remains open.
