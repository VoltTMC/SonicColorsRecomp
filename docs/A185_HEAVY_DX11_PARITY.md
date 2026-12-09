# A185 — Heavy load vs DX11 (corrected)

## Historical DX11 (preserved logs)

D3D11 on the same class of machine held **~60 unique_xfb at ~2200–2500 draws/xfb**
in Tropical Resort. Examples:

- `out/a5q_d3d11_xfbpace.log` — heavy ≥2k med **60.0**
- `out/a5q_d3d11_long_console.log` — 2427–2587 draws @ **60.0**
- `out/a5q_hitrate_2.log` / `out/a4k_compare_d3d_capture.log` — same

Earlier drafts of this note wrongly called heavy ~20 a “DX11 softlock band.”
That described **Vulkan**, not historical D3D11.

## Vulkan matched evidence (A181–A197, RTX 3080 scale 3)

| Window | draws/xfb | unique_xfb med |
|--------|-----------|----------------|
| Heavy a5q/a2g | ~2200–2500 | **~19–20** |
| Mid | ~650–900 | ~55–59 |

Vulkan heavy ~20 is a **regression vs DX11 ~60**, not parity.

## After A197

Clear/EFB/XFB are DX11-shaped (direct `VkGx_*`). Heavy unique **unchanged**
(~19–20). Remaining gap is nest BP/DL host cost + guest gap, not Seal/Record
ceremony. See `A197_DX11_CLEAR_EFB_XFB.md`.

## Follow-up

Do not chase mid-only micro-opts. Next work that can close heavy must cut
per-command nest BP/DL cost toward the old D3D11 ApplyBp/OnBP thinness, or the
guest gap that expands when GX is pegged. No VI / scale / drop-draws hacks.
