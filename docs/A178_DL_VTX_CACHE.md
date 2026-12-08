# A178 — Display-list packed vertex decode cache (**rejected**)

## Status

**Rejected / default OFF.** Matched a5q: hitPct **~4–6%**, heavy unique **regressed**
(~19→~15). Array bases / draws vary enough that DL-offset keys rarely hit; miss
path adds overhead.

## Opt-in

`SCR_A178_DL_VTX_CACHE=1` — cache `DecodePacked` during A177 IR replay only
(`GxDl_ReplayActiveAddr()`), keyed by `(dlAddr, off, count, stride, mat, arrays)`.

## Default

`SCR_A178_DL_VTX_CACHE` unset or `=0` — always decode.
