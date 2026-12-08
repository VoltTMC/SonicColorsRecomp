# A172 — Unlock BP shadow hot path

## Goal

`GX_ApplyBpWord` took `s_mu` on every non-nop BP to set `s_valid[reg]` /
`s_reestablish`. Heavy TR issues tens of millions of BP ops; the shadow is only
mutated on the GX FIFO/typed path (single GX thread). Mutex was leftover from
profile aggregation.

## Changes

Hot-path `s_valid` / `s_reestablish` updates run without `s_mu`.
`GxShadow_Reset` / `Invalidate*` keep the lock for admin/cross-thread use.
Profile counters still lock when `SCR_A5C_BP_PROFILE` / `SCR_A5A_PROF` is on.

## Tests

- `scr_a172_bp_shadow_unlock_test`, `scr_a172_defaults_on_test`
