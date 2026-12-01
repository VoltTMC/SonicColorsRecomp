# A7q — Native Resource Ownership

**Baseline:** A7p `0e69a30`  
**Code:** `runtime/render/native_resource_lifetime.*`, `NativeDrawPacket::resourceRetains`

## Model

| Concept | Meaning |
|---|---|
| **Identity** | Host opaque id (`Handle.id`) — key/hash mix or intern pointer bits; never a guest VA |
| **Generation** | Monotonic per-identity counter; mismatch ⇒ stale handle |
| **Ownership** | Existing specialised owners (A7b geom arenas, A7c/A7n tex cache, A7f intern tables, VkGx images) |
| **Reference** | `RetainTable` entries on a sealed packet (CPU-side) |
| **GPU lifetime** | A5q frame-slot fences + deferred `s_texRetire` / `s_efbCopyRetire` |
| **Retirement** | Remove from lookup → queue → wait all relevant fences → destroy once |

A7q does **not** replace A7c, A5o/A5p, or VkGx caches. It makes packet retention and generation/staleness explicit and testable.

## Packet retains

`NativeLifetime::BuildPacketRetains` runs during `AssembleDrawPacket` after A7p bindings. Failure clears the packet (no partial publish). `DrawPacketIsComplete` requires a sealed `resourceRetains` table.

Retained kinds include geometry slices, XF snapshot, shader/pipeline/layout/draw IR, shader params, resource layout/bindings, and per-map image/sampler identities.
