# A185 — Heavy load vs DX11 softlock regime

## Claim scope

Do **not** promise unique60 @ ~2400 draws/xfb. Historical DX11 A4A also collapsed
in that draw-count regime.

## Matched evidence (Vulkan A181–A184, RTX 3080 scale 3)

| Window | draws/xfb | unique_xfb med |
|--------|-----------|----------------|
| Heavy a5q/a2g | ~2200–2500 | **~19–20** |
| Mid | ~800–900 | ~55–58 (Phase 1 gate 60 not met) |

Draw counts match the DX11 softlock band (high draw outdoor). Remaining gap is
per-draw nest BP/DL cost + guest gap (~45 ms), not Flush shape.

## Follow-up

Only after nest µs (A184+) reach DX11 Flush+decode band at ~670 draws; then
guest-gap (A142) work. No VI / scale / drop-draws hacks.
