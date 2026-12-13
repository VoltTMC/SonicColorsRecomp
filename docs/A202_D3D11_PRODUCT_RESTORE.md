# A202 — D3D11 product restore / Vulkan drop

## Why

Vulkan nest cliff kept heavy TR unique well below the historical D3D11
gate (~60 unique @ ~2400 draws). Product direction: ship D3D11 again
(DXVK on Linux) and drop Vulkan as a selectable path.

## Changes

- Restore pre-A7v D3D11 GX renderer + DXVK / vkd3d / ImGui DX11 wiring.
- Product default `renderer = d3d11`. `vulkan` / `SCR_RENDERER=vulkan`
  coerce to D3D11 unless `SCR_ALLOW_VULKAN=1` (dev opt-in only).
- Settings Renderer combo is D3D11-only.
- D3D11 `BP()` / TLUT / PS fingerprint read `NativeBP` (A191 no longer
  mirrors `g_gx.bp` on the hot path).

## Gate

Matched RTX 3080 scale=1 uncapped a2g (`s3_a202_d3d11_a2g.log`):

| Window | unique_xfb | draws/xfb |
|--------|------------|-----------|
| Title / light | ~60 | ~70–140 |
| Heavy outdoor | ~50–57 (peaks ~60) | ~1000–2500 |

Title / mid hit the historical ~60 unique; heavy stays near the DX11
era envelope once Present/Apply are live again.
