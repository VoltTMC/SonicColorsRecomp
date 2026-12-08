# A181 — Immediate Vulkan Flush (DX11-parity baseline)

## Goal

Treat retired D3D11 A4A **immediate Flush** (live GX → keys/binds → DrawIndexed) as
the Vulkan baseline: skip seal/retain/Assemble tax on the hot path so matched a5q
`unique_xfb` sits in the DX11 mid band (~60).

## Flag

`SCR_A181_IMMEDIATE_FLUSH` (default **ON**):

1. Thin SubmitDraw ignores **material generation** (shader keys + `pipeGen` + tex
   identity still gate the packet shell — blend/Z stay correct).
2. Thin hits skip `BuildPacketRetains` / retain validation (Sync DrawIndexed returns
   before the next Flush; `VkGx_DrawPacket` does not consume `RetainTable`).
3. Draws go through `VkGx_DrawIndexedImmediate` (sticky pipe/desc/vb/ib + XF SSBO +
   A136 early-submit unchanged).
4. `SCR_A181_IMMEDIATE_FLUSH=0` restores A162 `matGen+pipeGen` thin gate + retain
   patch + `VkGx_DrawPacket` only.

FIFO / BP / XF / DL IR (A177) / A179 / EFB / XFB unchanged. No D3D11 backend restore.

## Stats

`A181-*: opt=… immHit=… immMiss=… immPct=…` (with `SCR_A5A_PROF` / present dump).

## Gate / matched evidence (RTX 3080, scale 3, no-vsync)

Logs under `out/a154_phase/s3_a181*`.

| Window | A181=1 | A181=0 |
|--------|--------|--------|
| Mid (~800–900 draws/xfb, a2g) | med **57.1** (n≈5 across runs; one near-mid 955 draws @ **58.7**) | med **58.7** @807 |
| Heavy (~2000+ draws, a5q) | med **20.1** | med **20.1** |
| Thin/imm hitPct (a5q +PROF) | **79.3%** | **79.3%** |
| thinSealMs (a5q +PROF) | **684.6** | **932.2** (retain path) |

Mid gate target was **≥ 58**. Default-ON lands the DX11-shaped path; mid unique is
**~57** (within noise of OFF / prior A179 ~56.8–58.7) — **not** claimed as DX11 60
baseline. Heavy unchanged (~20). matGen drop did not raise thinPct (keys+pipe already
gated the same shells); retain skip cuts thinSeal CPU.

Flip: `SCR_A181_IMMEDIATE_FLUSH=0` vs `1` on the same script.

## Tests

`scr_a181_immediate_flush_test`, `scr_a181_defaults_on_test`.
