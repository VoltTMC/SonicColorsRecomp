# A190 — DX11 A4A architecture on Vulkan (mandatory)

## End state

Production draws match retired DX11 A4A host shape; only the GPU API is Vulkan:

`FlushVulkan` → fill `GxImmediateDraw` from live BP/XF/tex/keys →
`VkGx_DrawIndexedA4A` → shader/PSO resolve → VB/IB/XF upload → `vkCmdDrawIndexed`.

**Not** Seal → Assemble → `NativeDrawPacket` → sealed SubmitDraw.

Clear / EFB / XFB: finished in **A197** (`VkGx_*` direct). No D3D11 restore (A7v).

## Flag

A190 is always on. `SCR_A187_GX_IMMEDIATE` is superseded. A188 BP gen-skip
defaults **off** as of A191 (`SCR_A188_BP_GEN_SKIP=1` opt-in) so A140 sticky
gens work under live Flush. Mid unique is **reported**, not a reason to flip
architecture off.

## Files

- `runtime/render/gx_immediate_draw.h` — live POD
- `runtime/gx/vk/vk_gx_compat.cpp` — `VkGx_DrawIndexedA4A` (ephemeral packet fields,
  sticky Program/Command/Description/RT; live XF pointers; no Seal/Assemble/retain)
- `runtime/gx/renderer.cpp` — Flush calls A4A only

## Evidence (RTX 3080, scale 3, no-vsync)

Logs `out/a154_phase/s3_a190*`.

| Window | Result |
|--------|--------|
| a2g mid (~650–900 draws) | med **~53** (samples 51.6–54.8) |
| a5q heavy (≥2000) | med **~19.8** |
| PROF `a4aDraw` | **~2.3M** (path live) |
| stall | none |

Architecture lands regardless of mid unique vs 60.
