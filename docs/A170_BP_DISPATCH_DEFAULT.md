# A170 — Default-on BP bulk dispatch

## Goal

`SCR_A104_BP_DISPATCH` already coalesced consecutive `0x61` BP opcodes into one
dispatch run (shared timing note; `LoadBP` still per word) but stayed opt-in.
Heavy TR DLs issue tens of millions of BP ops/XFB window; default-on removes
per-op dispatch overhead on the nestDecode path after Flush method parity (A169).

## Changes

`SCR_A104_BP_DISPATCH` default **ON** (`!= '0'`). Opt out: `=0`.

## Tests

- `scr_a170_bp_dispatch_default_test`, `scr_a170_defaults_on_test`
