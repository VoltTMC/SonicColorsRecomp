# A169 — Direct DrawPacket on full SubmitDraw path

## Goal

Thin hits already called `VkGx_DrawPacket` directly. Non-thin draws still went
Seal→Assemble→`RecordDraw`→`ExecuteFrameCommand`→`DrawPacket`. Record for draws
only wrapped the packet pointer and merged frame retains; DX11 Flush never had
that indirection.

## Changes

`SCR_A169_DIRECT_DRAW_PACKET` (default **ON**):

1. After `AssembleDrawPacket` into `LastDrawPacket`, call `VkGx_DrawPacket` and
   return (same endpoint as A162 thin).
2. Clear/EFB/XFB still use FrameCommand Record/Execute.
3. `SCR_A169_DIRECT_DRAW_PACKET=0` restores Record→Execute for draws.

## Tests

- `scr_a169_direct_draw_packet_test`, `scr_a169_defaults_on_test`
