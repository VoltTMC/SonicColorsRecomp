# A7s — Vulkan Attachment Execution

## Entry

`VkGx_ExecuteFrameCommand` / `VkGx_DrawPacket` require sealed targets:

- Clear → `cmd.clear.target`
- EFB copy → `cmd.efb.sourceTarget`
- Draw → `packet.renderTarget`

`RequireSealedPrimaryTarget` checks sealed schema, primary id, generation/size vs `PublishPrimary`, and live `s_efbW/H`. Pipeline colour/depth/sample fields must match the target's `Compatibility`.

## What Vulkan does not do

- Read `g_gx` / BP for the active EFB
- Infer attachments from the last GX command
- Reconstruct dimensions from guest VI structures
- Switch targets mid-draw based on later GX state

## What stays in VkGx

Existing `s_efbPass` / `s_efbFb` / `BeginEfbPass` / barriers / blits. A7s binds them to an explicit native identity rather than introducing a second attachment manager. Sync Record→Execute and VI/XFB pacing are unchanged.
