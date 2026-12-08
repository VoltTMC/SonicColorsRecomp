# A156 — Picture EventWait burst (rejected)

Hypothesis: bursting `EventWait` at `8052F568` / `80524404` would let the
worker run extra Sets per host field. Opt-in `SCR_A156_EVENT_WAIT_BURST=1`.

Evidence: worker Sets at `80524c9c` / `80524f8c` roughly tripled, but begin
Set `80524360` and unique XFB/s stayed ~20 (hist 3). A blocked waiter needs
a real Set; shared synth budget also left `80524404` at 1/XFB. Default **off**.
