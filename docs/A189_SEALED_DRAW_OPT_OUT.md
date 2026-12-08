# A189 — Sealed draw path opt-out (behind A187)

After A187 lands:

- Production default remains **sealed** SubmitDraw (`SCR_A187_GX_IMMEDIATE` OFF —
  mid≥60 gate not held).
- When A187=1: `NativeRender_SubmitDraw` redirects to `SubmitDrawLive` /
  `VkGx_DrawIndexedLive`; RetainTable skipped on Assemble.
- No mass-delete of `native_*.cpp`. Clear/EFB/XFB native ops unchanged.
- Full sealed-path deletion deferred until mid unique ≥60 is stable on the live path.
