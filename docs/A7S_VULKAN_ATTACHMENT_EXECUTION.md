# A7s — Vulkan Attachment Execution

## Entry

`VkGx_ExecuteFrameCommand` / `VkGx_DrawPacket` require sealed targets:

- Clear → `cmd.clear.target`
- EFB copy → `cmd.efb.sourceTarget`
- Draw → `packet.renderTarget`

A7s introduced `RequireSealedPrimaryTarget` (primary id + `MatchesPrimary` + live size). **A7t removes that singleton path** in favour of `ResolveSealedTargetAttachments` (exact AttachmentRef id+generation). See [`A7T_VULKAN_TARGET_RESOLUTION.md`](A7T_VULKAN_TARGET_RESOLUTION.md).

## What Vulkan does not do

- Read `g_gx` / BP for the active EFB
- Infer attachments from the last GX command
- Reconstruct dimensions from guest VI structures
- Switch targets mid-draw based on later GX state

## What stays in VkGx

Existing `s_efbPass` / `s_efbFb` / `BeginEfbPass` / barriers / blits. A7s binds them to an explicit native identity rather than introducing a second attachment manager. Sync Record→Execute and VI/XFB pacing are unchanged.
