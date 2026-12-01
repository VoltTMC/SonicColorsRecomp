# A7l — Vulkan Draw Boundary

## Inputs to `VkGx_DrawPacket`

| Input | Source |
|---|---|
| Vertex / index bytes | Packet arena refs |
| Layout / topology / pipeline | Packet interned IR |
| Shader modules | Packet keys + A5o/A5p module cache |
| XF SSBO | Packet `xfmem` |
| VS/PS UBO | Packet value constants |
| Textures / samplers | Packet binds → VkGx image/sampler caches |
| Viewport / scissor | Packet dynamic values |
| Pipelines | Packet `NativePipeline` → A5p `s_pipes` |
| Descriptors / rings / fences | Vulkan backend state |

## Must not

- Read `g_gx` / BP / CP / VAT / VCD
- Decode guest vertex/texture memory
- Treat `GfxDrawBatch` as authoritative (staging only; `VkGx_Draw` rebuilds a packet for compatibility)

## D3D11

Legacy path still uses `Flush` → D3D with `HostVertex` / GX keys. Not packet-driven.
