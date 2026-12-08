# A158 — Picture begin/driver/wait are free; main paces them

Evidence: `out/a154_phase/s3_a158b`, `s3_a158c`. `SCR_A151_TRACE=1`.

Live picture object uses shifted vtable `807a7e38`. Driver `fn_80020EDC`
calls begin at `+0x1EC` and end at `+0x1F4` (end → wait). Caller LR
`8053e974` from `fn_8053E908` (slot 3) ← `fn_8053E8C0` ← `fn_80014BD0`.

On heavy windows: Begin ~0.00 ms, Wait ~0.07 ms, Driver ~0.12 ms, but the
gap between Driver calls is ~50 ms — the main loop period. A157 already
showed `PictureFrameUpdate` tick 1→1. See A159 for the real gate
(`GXDrawDone` inside `MainFrameUpdate`).
