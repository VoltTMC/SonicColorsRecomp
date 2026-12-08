# A187 — GX-immediate Vulkan (DX11 A4A shape)

## Flag

**Superseded by A190** (mandatory A4A Flush). Historical note:

`SCR_A187_GX_IMMEDIATE` (was default OFF — mid≥60 gate not held; A190 forces A4A):

1. `FlushVulkan` → `VkGx_DrawIndexedLive` (not sealed `NativeRender_SubmitDraw`).
2. Live path: SealXf/Geom/Cmd; patch LastDrawPacket when keys/tex/layout match
   (ignore mat/pipe gens); else SealTex/Mat/Pipe + Assemble **without RetainTable**.
3. Draw via `VkGx_DrawIndexedImmediate`.
4. Unset / `=0` keeps sealed A181/A162 SubmitDraw (production default).

A7u: GX types stay in `runtime/gx/vk/vk_gx.h` (compat); `vulkan_backend.h` stays
GX-free. Boundary relaxed only for the live draw *entry* through the compat layer.
`scr_a7u_vulkan_backend_boundary_test` stubs `VkGx_DrawIndexedLive` + GfxNative flags.

## Related

- **A188** `SCR_A188_BP_GEN_SKIP` (default follows A187): NativeBP skips mat/pipe
  generation bumps; Flush rebuilds mat/pipe from live BP, may reuse tex sticky.
- **A189**: sealed SubmitDraw remains production default; when A187=1,
  `NativeRender_SubmitDraw` redirects to live. No mass-delete of `native_*`.

## Gate / matched evidence (RTX 3080, scale 3, no-vsync, noprof)

Logs under `out/a154_phase/s3_a187*`.

| Config | Mid (~650–950 draws) | Heavy (≥2000) |
|--------|----------------------|---------------|
| A187=1 + A188=1 (a2g pooled) | med **~50** (max 57.7; n=14) | ~17–20 |
| A187=1 A188=0 (a2g) | med **~50** | ~16–17 |
| A187=0 sealed (a2g) | med **~47** | ~15 |
| Prior A181 mid band | **~57–58** | ~20 |

**Gate was mid unique med ≥ 60.** Not met → default **OFF** (stop rule). Live path
remains opt-in for A/B. Heavy report-only (~20). Flush est / A140 prep under A187=1
PROF: `prepPct ~72%`, `liveDraw` counted on present dump.

## Tests

`scr_a187_gx_immediate_test`, `scr_a7u_vulkan_backend_boundary_test`.
