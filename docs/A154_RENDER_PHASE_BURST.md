# A154 — Thread-B phase burst + demote-drain (rejected for throughput)

Same binary / config as A151–A153: scale 3, `frame_rate=60`, vsync off,
Vulkan, RTX 3080, `tools/a5q_tr1_enter.txt`. Evidence: `out/a154_phase/`
(`s3_phase`, `s3_drain`, `s3_gxdrain`).

`SCR_A154_RENDER_PHASE_BURST` defaults **off**.

## Why A152 left Thread B on real VI

`fn_8063A420` (`VIWait` LR `8063A450`) is the once-per-field Resume of
`manager+0x398` (`fn_8063A520`). Heavy windows show ~3 waits/XFB at that LR.
A152 only burst Thread A (`8063A4E8`); Thread C still got one Resume per host
field.

## What was tried

1. **Separate synth budgets** for Thread A and Thread B (2 synth + 1 real per
   XFB, SDA bump + callbacks + VI-queue wake). Thread B VIWait enters rose
   (~1665/window) and Resume `8063A480` matched — but Thread C fiber switches
   stayed **~185** (1/host field). Unique XFB/s **~20**, hist **3**.
2. **Cause:** `SelectThread(0)` only preempts when the RUNNING thread’s priority
   number is *strictly worse* than the best READY. Equal priority keeps Thread B.
   Synth VIWait never sleeps, so C stays READY and never runs until B’s real
   sleep.
3. **Demote-drain after Resume `8063A480`:** temporarily set caller priority
   below C, Yield until C’s suspend count &gt; 0, restore. Thread C switches
   rose to **~555** (3/host field). GX worker `80607eb0` stayed **~1040** /
   ~11 ms. Unique XFB/s still **~20**, hist **3**.
4. **Same demote-drain + up-to-2 re-Resume on GX kicks** `801269c0` /
   `803441ec`. GX switch count unchanged. Unique XFB/s still **~20**.
5. **After C Suspend, `OSWakeupThread` on the last `803414E0` cond-sleep
   queue** (A155). Unique XFB/s still **~20**; GX still ~1040.
6. **`--fps 0` uncapped `FrameLoopWait`** (no A154): heavy unique XFB/s still
   **~20**, hist **3**, `guest_vi_hz` ~60. FrameLoopWait is not the gate.

No softlock / `DEVICE_LOST` on these runs. `guest_vi_hz` stayed ~60.

## What this proves

Three Thread-C slices can finish inside one host field. That is not enough to
move unique XFB. The GX worker’s slice rate and the EFB→XFB issue rate stay on
the three-field grid even when FrameLoopWait skips VI. Next lead: which
`fn_805393B8` Set (or other signal) marks a picture complete and why it only
fires every three host fields.

## Tests

`scr_a154_render_phase_burst_test`, A152–A153 mirrors: OK.
