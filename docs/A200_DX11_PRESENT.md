# A200 — DX11-cheap Present (GPU join, no CPU draw-fence wait)

## Changes

- Default `SCR_A200_DX11_PRESENT=1`: Present uses the draw→present **semaphore**
  join only (same as experimental `SCR_A4N_PRESENT_ASYNC`), no CPU
  `WaitForFences` before Acquire/SubmitPresent.
- Perf present timing ends before NandAutosave / A4m prof logs so status
  `present ms` matches real Present work (D3D11 `Video_Present` shape).
- Stage timers: `presentDrawKickNs` (EndEfbPass+QueueSubmit) + `presentWallNs`.

Opt out: `SCR_A200_DX11_PRESENT=0` (A124 safe-chain CPU fence join).

## Gate

Heavy unique toward DX11 **~60**. Present status toward D3D11 **~0.05–0.07 ms**.

## Evidence (RTX 3080, scale 3, noprof)

| Config | Heavy unique | Heavy present ms | Mid |
|--------|--------------|------------------|-----|
| A199 safe chain | ~19.1–19.5 | ~8.5 (timer incl. fence) | ~57 |
| A200 default | **~19.8–20.0** | **~0.12–0.13** | **~59.0–59.4** |
| D3D11 historical | ~60 | ~0.05–0.07 | ~60 |

`out/a154_phase/s3_a200_a2g_r*.log`, `s3_a200_a5q_r1.log`. No device lost.

**Present is DX11-cheap. Heavy unique unchanged** — remaining cliff is nest
DL/draw CPU (`copyMs` / decode), not Present.

## Follow-up

Cut nest geom copy / DL host cost toward D3D11 DrawIndexed cheapness. No VI /
scale / drop-draws hacks.
