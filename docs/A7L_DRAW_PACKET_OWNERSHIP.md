# A7l — Draw Packet Ownership

## Lifetime

Packet references remain valid through Sync record of that draw. Arena / texture / IR lifetimes are unchanged from A7a–A7k (ping-pong geom, shared tex cache, interned IR, fence-safe A5q image retirement).

## Value vs reference

| Field | Kind |
|---|---|
| viewport, scissor, vs, ps, vsKey, psKey, tex binds (sampler fields) | **Value copy** at assemble |
| verts, indices, xfmem, layout, draw, pipeline, shader, tex.rgba | **Reference** to sealed host storage |

Mutating `GfxDrawBatch` or GX globals after assemble cannot change value fields. Referenced arenas stay immutable for the lease (next Seal of the same slot may overwrite after Sync consumed the packet).

## Failure

Incomplete seals → `AssembleDrawPacket` fails (`sealed=0`); nothing reaches `VkGx_DrawPacket`. Prior packets unaffected.
