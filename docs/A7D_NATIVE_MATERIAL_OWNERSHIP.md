# A7d — Native Material Ownership

**Baseline:** A7c `a365527`  
**Scope:** Immutable host-owned material + shader-key sealing. Sync submission unchanged.

## Audit inventory

| Category | Fields | Where used |
|---|---|---|
| **Shader identity** | `VSKey`, `PSKey` | SPIR-V / module cache; `memcmp` + hash accel (A5o/A5p) |
| **Per-draw parameters** | `VSConstants`, `PSConstants` | Dynamic UBO upload in `VkGx_Draw` |
| **Pipeline (non-shader) state** | `topo`, `cull`, depth*, `blendMode`, `colorWriteMask`, `pixelFormat` | `PipeKey` with vs/ps hashes |
| **Dynamic cmd state** | `viewport`, `scissor` | `vkCmdSetViewport` / scissor |
| **Not in material seal** | Live `g_gx.bp` / XF regs after Flush | Compatibility front-end only |

`BuildVSKey` / `BuildPSKey` already `memset` then fill from BP/XF into **value** members on `GfxDrawBatch`. A7d formalises host ownership: keys enter a shared identity cache; constants + raster fields enter per-draw ping-pong slots; batch is rewritten from that host storage.

## Contract

- After seal, Vulkan must not read live BP/TEV for that draw’s material.
- Shader identity is shared by exact `VSKey`/`PSKey` equality (`operator==` / `memcmp`).
- Hash (`NativeRender_HashShaderKeys`) is a lookup accelerator only; collisions fall back to equality scan.
- Two draws may share identity and keep distinct `vs`/`ps` constants.
- Failed seal (alloc) aborts `SubmitDraw` like A7a–A7c.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK |
| 35s unopt @ 1201 XFB | `a7dMatSeal=207965`, `a7dMatShare=207871`, `a7dMatFail=0`, `a7dShaderIds=94` |
| Units | `scr_a7a`–`scr_a7d_material_ownership_test` PASS (Linux + Wine MinGW) |

No speedup claimed. High share ratio = repeated identities reuse the host key cache. A5q outdoor visual sign-off remains open.
