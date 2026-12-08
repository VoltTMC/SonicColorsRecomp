# A159 — GXDrawDone is the three-field gate

Same binary / config as A151–A158: scale 3, `frame_rate=60`, vsync off,
Vulkan, RTX 3080, `tools/a5q_tr1_enter.txt`. Evidence: `out/a154_phase/`
(`s3_a158c`, `s3_a159`, `s3_a159_sync`).

`SCR_A151_TRACE=1` logs the new timers. `SCR_A159_DRAWDONE_SYNC` defaults **off**.

## What A158 measured

| Call | Heavy (~2200 draws) | Mid (~1500) |
|---|---:|---:|
| `PictureFrameBegin` / `Driver` / `Wait` | ~0.0 / ~0.1 / ~0.07 ms | same |
| `MainRenderWalk` (`fn_8053F07C`) | **~0.01 ms** | ~0.01 ms |
| `MainFrameUpdate` (`fn_800115BC`) | **~30–35 ms** | ~24 ms |
| `MainGxSync` (`fn_80012670`) | ~7–12 ms | ~8 ms |
| `GXDrawDone` (`fn_80369F10`) | **~25–30 ms** | ~12–21 ms |

`unique_xfb` tracks `simulation_hz`. Picture begin/driver/wait and the post-picture
render walk are not the gate. Almost all of `MainFrameUpdate` wall time is one
`GXDrawDone` (LR `80043D94` inside `fn_80043CDC`, before this frame’s picture
path). A second `GXDrawDone` in `MainGxSync` is shorter once the FIFO is drained.

DrawDone time scales with draw count (~12 ms at 800–1500, ~25 ms at 2000+),
matching the A150/A151 fields/XFB staircase (1 / 2 / 3).

## What DrawDone waits for

Guest `GXDrawDone` writes PE finish into the gather pipe, then
`OSSleepThread` (LR `80369FAC`) until the PE finish ISR (`fn_8036A290`) sets
SDA−0xA8F8. That interrupt is raised when the **GX thread** finishes decoding
and executing the pending FIFO (`topDecode` ≈ 18–19 ms/XFB in A139–A140).

A152’s “~1 ms” sleep summary for `80369fac` was wrong as a gate metric: whole
`GXDrawDone` is ~25 ms on heavy windows; A152’s own sleep totals imply only a
couple of ms of bookkeeping around a much larger drain.

A141 noted guest gap ≫ `topDecode` and advised not chasing decode next. On the
heavy a5q path the gap **is** the DrawDone PE wait for that decode: guest idle
spins (A150) while the GX thread runs. Cutting `topDecode` cuts DrawDone cuts
fields/XFB.

## Rejected: `SCR_A159_DRAWDONE_SYNC`

Publish + `GX_SyncGPU` + run `fn_8036A290` instead of `OSSleepThread` at
`80369FAC`. Removes any interrupt-delivery pad past decode. Matched a5q:
DrawDone mean still **~25.7 ms**, unique **~20**, hist still 3. No softlock.
Default **off**.

## What would move unique XFB/s

Need heavy DrawDone ≲ **~10–12 ms** (under one VI field with margin) so main can
complete a picture every field. That is the A140 follow-up: exclusive vertex
decode + Flush `SubmitDraw` CPU inside `nestDecode` / `topDecode`, not Present,
TEV, chunk size, VI burst, or picture Event/tick clamps (A152–A158).

## Hooks added (measure-only unless noted)

| Override | Address | Role |
|---|---|---|
| `MainFrameUpdate` | `800115BC` | gap body |
| `MainGxSync` | `80012670` | post-update GXDrawDone |
| `MainRenderWalk` | `8053F07C` | post-picture walk (fast) |
| `GXDrawDone` | `80369F10` | PE wait / decode drain |
| `OSSleepThread` @ `80369FAC` | — | opt-in A159 sync (off) |
