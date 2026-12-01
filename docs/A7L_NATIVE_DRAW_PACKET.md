# A7l — Native Draw Packet

**Date:** 2026-12-01  
**Tip:** extends A7k (`360c822`)

## Contract

`NativeDrawPacket` is the authoritative host draw object consumed by Vulkan (`VkGx_DrawPacket`).

| Group | Contents | Ownership |
|---|---|---|
| Geometry | `verts` / `indices` slices, counts, stride | A7b arena |
| Layout / draw / pipe / shader | interned IR pointers | A7f–A7k |
| XF | `xfmem` + dirty/generation | A7a snapshot |
| Material params | value-copied `VSConstants` / `PSConstants` / keys | A7d |
| Textures | `GfxTexBind[8]` value + host pixel refs | A7c |
| Dynamic | viewport / scissor values | A7d snapshot |

No `Vk*` handles, guest VAs, or `g_gx` pointers.

## Flow

```
Flush → GfxDrawBatch (staging)
  → SealDrawBatch (A7a–A7k)
  → AssembleDrawPacket → NativeDrawPacket
  → VkGx_DrawPacket → GPU record (Sync unchanged)
```

## Evidence (RTX 3080, ~35s unopt)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 clear frames |
| ~901 XFB | `a7lPkt=70623` `a7lSubmit=70623` `a7lFail=0` `a7lSealMs≈17.2` |
| Match | `a7lPkt == a7aSubmit == a7kPipe`; `unsup=0` |
| Units | A7a–A7l PASS (Linux + Wine) |

Packet assemble is pointer/value aggregation (no geom/tex deep copy). No FPS claim vs A7k. A5q outdoor visual sign-off remains open.
