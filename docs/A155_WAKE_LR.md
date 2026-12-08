# A155 — Non-idle OSWakeupThread LR histogram

Under `SCR_A151_TRACE=1`, `--perf` logs `A155-wake` (idle `803EBF3C`
wakeups excluded). Evidence: `out/a154_phase/s3_wake_lr.log`.

## Heavy Tropical Resort (~2400 draws, unique XFB/s ≈ 20, ~185 VI/window)

| Caller LR | Role | n/window |
|---|---|---:|
| `803412c4` | mutex unlock wake | ~16k |
| `80555e90` | `fn_80555E70` SignalCond | ~1400 |
| `803414d4` | `OSWaitCond` handoff wake | ~1510 |
| `8035278c` | VI post-callback path | ~185 (1/field) |
| `805393f0` | `fn_805393B8` Set → SignalCond | ~122 (~2/XFB) |
| `8036a2fc` | GX-adjacent wake | ~122 (~2/XFB) |

Light windows (~70 draws, unique ≈ 60) keep `80555e90` / `803412c4` high but
do **not** show `805393f0` in the top slots.

## EventSet caller LRs (`A155-set`)

Heavy windows show four Set sites at **~1 per unique XFB** each
(~61/window with hist 3≈62):

| Caller LR | In function | Event offset |
|---|---|---|
| `80524360` | `fn_80524278` | `obj+0x3B8` (if `+0x568 & 4` clear) |
| `80524c9c` | near `fn_80524B4C` path | `obj+0x390` |
| `80524f8c` | same cluster | — |
| `805180cc` | near `fn_80517xxx` | `obj+0x6C` |

Light windows log `A155-set: none` in the top dump (Sets may be absent or
below the slot cap). `8036a2fc` is GX PE-finish wake (`fn_8036A290`, SDA−0xA8F0),
~2/XFB — matches `GXDrawDone`, not the three-field gate.

## EventWait caller LRs (`A155-ewait`)

Heavy: `80524404` and `8052f568` at **~1/XFB** (same n as the Set sites).
The gap-dominating `803414e0` sleeps are **not** these EventWaits — they
come from the `fn_80555E1C` / `80555e90` cond path (high-rate wakes).

So the picture cadence matches a game-object Event handshake
(`80524404` ↔ `80524360` cluster), not render VIWait / Thread-C / GX kick
rate. Next: what ticks that object only once per three host fields.

## Prior A154/A155 attempts (still ~20 unique)

Demote-drain of Thread C, GX kick burst, cond-queue wake after C, and
`--fps 0` FrameLoopWait skip all left hist **3**.
