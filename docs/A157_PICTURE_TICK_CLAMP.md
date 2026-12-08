# A157 — Picture tick clamp (rejected)

Hypothesis: `fn_80524B4C` converts dt into tick>1 at `obj+0x4F4` on heavy
scenes and spans three VI fields. Opt-in `SCR_A157_PICTURE_TICK_CLAMP=1`.

Evidence (`SCR_A151_TRACE`, a5q): stock `mode=0` already yields **tick 1→1**
on ~2400-draw windows; update ~0.06 ms. Forcing `+0x550=1` does not move
unique XFB/s (~20) or hist 3. Default **off**.
