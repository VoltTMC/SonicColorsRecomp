# A153 — GX worker Suspend/Resume (rejected for throughput)

Starting from the A152 tip. Same binary: `./out/SonicColorsRecomp`.
Config `internal_scale = 3`, `frame_rate = 60`, `vsync = false`, Vulkan,
RTX 3080. Route `tools/a5q_tr1_enter.txt`. Evidence: `out/a153_suspend/`
(`s3_default`, `s3_yield`, `s3_resume_burst`).

`SCR_A153_GX_SUSPEND_SKIP` and `SCR_A153_GX_RESUME_BURST` default **off**.

## Lead

Heavy GX worker `fn_80607EB0` Suspends itself after each slice
(`OSSuspendThread` LR `80608038` on `obj+0x1788`). Resume kick helper
`fn_80607EA0` is indirect-only. Event objects: `fn_805393B8` = Set;
`fn_80539370` = Reset (not SignalCond). `803414e0` remains `OSWaitCond`
sleep.

## What was tried

1. **Skip dense self-Suspend** LR `80608038` (`fn_80607EB0`) with a
   3-field XFB progress gate. Unique XFB/s **~5**, hist all **4+**,
   worker busy-loop starved idle/VI (`SelectThread` ~1.8M/window).
2. **Same skip + one `YieldGuestThreads`.** Same regression.
3. **Skip dense self-Suspend** LR `8063A5C8` (`fn_8063A520`, thread at
   `manager+0x398`, Resumed once/field from `8063a480`). Unique XFB/s
   stayed **~20**, hist **3** (idle VI-PC share drops; no FPS win).
4. **Resume burst** (`SCR_A153_GX_RESUME_BURST=1`): after dense Resume,
   Yield/re-Resume up to twice while `thread+0x2CC > 0`. Tried on all
   Resumes and restricted to kick LRs `801269c0` / `803441ec`. Unique
   XFB/s stayed **~20**, hist **3**. No softlock.

Current opt-in skip LR is `8063A5C8` (the less harmful of the two).

### A153-resume LRs (heavy, ~3 s window)

| Caller LR | Role (approx) | Rate |
|---|---|---|
| `8063a2a0` | `fn_8063A220` Resume `manager+0x78` | ~500/s |
| `801269c0` | Resume kick (not `80607EA0` itself) | ~340/s |
| `803441ec` | OS/thread path | ~260/s |
| `8063a480` | render VI loop Resume `+0x398` | ~60/s (1/field) |

## Left in the tree

- `OSSuspendThread` / `OSResumeThread` overrides + A153-resume histogram
  under `SCR_A151_TRACE=1`.
- Opt-in `SCR_A153_GX_SUSPEND_SKIP` / `SCR_A153_GX_RESUME_BURST` (default
  **off**).

## Next lead

`801269c0` is the dense Resume kick rate that is not once-per-field.
Identify that caller and what paces it to host VI; collapse that pacing
without skipping Suspend or VIWait.

## Tests

`scr_a153_gx_suspend_skip_test`, A143–A148, A152: OK. No `DEVICE_LOST`.
