# A7g — Native Vertex Layout

**Date:** 2026-12-01  
**Tip:** extends A7f (`50146ad`)

## Structure

`runtime/render/native_vertex_layout.h` — backend-independent host layout IR:

| Type | Role |
|---|---|
| `Semantic` | Position, normal, NBT, colours, texcoords, matrix indices |
| `HostFormat` | `F32x3` / `F32x2` / `Unorm8x4` / `U32x3` (host buffer only) |
| `Attribute` | Semantic, format, offset, location, presence, normalisation |
| `Layout` | Stride, binding, attrib mask, attribute table (immutable) |

## Identity

- Equality: `memcmp` on canonical `Layout`
- Hash: FNV-1a accelerator only; `Intern` scans on collision
- Sharing: `NativeVertex::Intern` returns stable `const Layout*`
- Pipeline keys store the interned pointer + hash (collision-safe)

## Host buffer contract

**A7g** described presence on a HostVertex-shaped binding. **A7h** advances this: sealed Vulkan draws use a **packed** stream (`schemaVersion=2`) whose offsets/stride match uploaded bytes. GX formats are still converted by the vertex loader to HostVertex first; packing copies only required attributes.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| 35s unopt @ 1201 XFB | `a7gLay=228685`, `a7gHit/miss=228673/12`, `a7gUnique=12`, `a7gFail=0`, `a7gMatchFail=0`; `unsup=0` |
| Units | `scr_a7g_native_vertex_layout_test` + A7a–A7f PASS (Linux + Wine) |

No speedup claimed. A5q outdoor visual sign-off still open. D3D11 keeps fixed HostVertex VI without this IR.
