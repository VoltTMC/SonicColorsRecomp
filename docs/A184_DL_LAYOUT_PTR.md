# A184 — DL replay layout pointer sticky

## Change

1. `GxDl` Replay no longer copies `VertexLayout` per draw; passes `vatCache[].l`.
2. `Render_Draw` A140 InputSnapshot hit path accepts **pointer identity** while
   `GxDl_ReplayActiveAddr()!=0` (skips `memcmp` of layout).
3. `Render_ClearA140DlLayoutPtr()` at Replay end (vatCache stack dies).

## Gate

Matched mid unique / nest dl cat vs A182 ledger. No correctness change to decode.
