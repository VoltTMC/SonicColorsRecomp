# A197 — DX11-shaped Clear / EFB / XFB (finish A190)

## End state

Clear, EFB→tex, and XFB present match retired DX11 A4A host shape (same rule as
A190 draws): **live GX state → one thin `VkGx_*` call**.

| Op | Path |
|----|------|
| Clear | `VkGx_ClearEfb(...)` |
| EFB→tex | build `NativeEfbCopyRequest` (A106 fingerprint) → `VkGx_CopyEfbToTexture` |
| XFB | `VkGx_PresentXfb` + `NativeRender::EndFrame` (frame boundary) |

**Not** `NativeRender_Clear` / `CopyEfb` / `PresentXfb` Seal → Record →
`ExecuteFrameCommand`.

Always on. No opt-in flag. A191 empty-Flush skip + same-frame EFB coalesce kept.

## Why

A190 thinned draws only; Clear/EFB/XFB still paid Seal/Record host tax. That wrap
only unpacked into the same `VkGx_*` APIs — pure ceremony vs DX11 immediate blit.

## Heavy gate (primary)

Matched RTX 3080, scale 3, noprof:

| Script | Heavy (≥2000 draws) med unique | Mid (sanity) |
|--------|--------------------------------|--------------|
| a2g ×3 (`s3_a197_a2g_r*`) | **~19.1** (n=48, max 20.4) | ~57.4 |
| a5q ×3 (`s3_a197_a5q_r*`) | **~19.8** (n=105, max 27.9) | — |

`unsup=0`, no DEVICE_LOST. A197 path live (startup log).

**Heavy unique did not move** vs pre-A197 (~19–20). Removing Seal/Record was
necessary DX11 shape parity; it is **not** the remaining heavy cliff (nest BP/DL
CPU + guest gap). Stop here — do not invent mid micro-opts.

Historical D3D11 held **~60** @ ~2400 draws (`out/a5q_d3d11_*.log`); see A185
correction.

## Evidence

`out/a154_phase/s3_a197_a2g_r*`, `s3_a197_a5q_r*`.
