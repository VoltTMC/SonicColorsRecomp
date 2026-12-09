# A199 — DX11-era ApplyBp port (pre-A7v)

## Changes

- `GX_ApplyBpWordCore`: inline mask/peek + `NativeBP::CommitReg` (no `PrepareWord`).
- Under A191: `CommitReg` stores the word and marks semantics dirty; `UpdateSemantics` /
  `RebuildAllSemantics` run at `FillMaterialBpFields` / `PipelineSnap` (`EnsureSemanticsFresh`).
- `MaterialSemanticChanged` / pixel format read GEN_MODE / `regs[0x43]` so deferred
  derived state stays correct.
- Startup log with A191 enable.

Pre-A7v reference: `e004c8d` / `280653f^` `gx_shadow` Apply (thin `g_gx.bp` store).

## Gate

Heavy `unique_xfb` (≥2000 draws) toward DX11 **~60**. Mid is sanity only.

## Evidence (RTX 3080, scale 3, a2g×3 noprof)

| Run | Heavy med | Mid med |
|-----|-----------|---------|
| A197 a2g | ~18.5–20 | — |
| A199 a2g | **19.1** (n=48) | 56.8 |

`out/a154_phase/s3_a199_a2g_r*.log`. **Heavy unchanged vs ~19–20.**

## Profile (why Apply was not the cliff)

With `SCR_A5A_PROF=1` (`s3_a199_prof_a2g.log` / `s3_a199_present_prof.log`):

- `a4aFlush` path already ~DX11-shaped (A190); Apply thinness is a small slice of
  `bpHandler`.
- Status **present ~8.5 ms** heavy vs D3D11 **~0.07 ms** (`out/a5q_d3d11_*.log`).
- A138: almost all present CPU is **drawFlush fence wait** (~5 ms/XFB avg).
- Remaining nest tax: DL replay + OnBP/Present, not PrepareWord/UpdateSemantics.

## Follow-up

A200: DX11-cheap Present (cut CPU draw-fence join toward D3D11 `Video_Present` ~0.05 ms)
without restoring D3D11. No VI / scale / drop-draws hacks.
