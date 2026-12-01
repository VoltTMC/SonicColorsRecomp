# A7r — Vulkan Frame Execution

**Entry points:** `VkGx_ExecuteFrameCommand`, `VkGx_ExecuteFrame`

| Kind | Dispatches to |
|---|---|
| Draw | `VkGx_DrawPacket` (sealed packet) |
| Clear | `VkGx_ClearEfb` |
| EfbCopy | `VkGx_CopyEfbToTexture` (from sealed `NativeEfbCopyRequest`) |
| XfbPresent | `VkGx_PresentXfb` |

No GX globals, BP/CP/XF decode, or guest VAs. `GfxDrawBatch` is not an authoritative input.

`ExecuteFrame` on a sealed history skips Draw markers whose live packet pointer was cleared after Sync execute (identities remain in retains).
