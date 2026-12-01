# A7j — GX Primitive Translation

All GX modes used by Sonic Colors expand at the compatibility boundary into **list** topologies. Vulkan never receives strips, fans, or quads.

| GX prim | Mode | Native topology | Index generation |
|---|---|---|---|
| 0, 1 | Quads | TriangleList | `(i,i+1,i+2)` + `(i,i+2,i+3)` per 4 verts |
| 2 | Triangles | TriangleList | `(i,i+1,i+2)` |
| 3 | Strip | TriangleList | odd: `(i+1,i,i+2)` even: `(i,i+1,i+2)` |
| 4 | Fan | TriangleList | `(0,i,i+1)` |
| 5 | Lines | LineList | pairs `(i,i+1)` |
| 6 | Line strip | LineList | consecutive pairs |
| 7 | Points | PointList | one index per vertex |

Null position indices (`skip`) drop affected primitives. Shared implementation: `NativeDraw::ExpandGxPrimitive` (also used by `Render_Draw`).

Unsupported `gxPrim` outside 0..7 fails expansion and does not submit.
