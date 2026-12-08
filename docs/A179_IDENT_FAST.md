# A179 — Identical indexed XF / BP fast path

## Goal

Close the remaining mid-draw gap vs DX11 A4A (~60 unique @ ~670–870 draws).
Vulkan already matches Flush method (A162–A169) and DL IR replay (A177); residual
host cost includes **Flush-before-compare** on indexed XF (unlike A107 Imm XF) and
`PrepareWord` on identical BP nops.

## Change

`SCR_A179_IDENT_FAST` (default **ON**):

1. **Indexed XF**: convert guest BE → host words **before** Flush; if payload
   matches `NativeTransform` (A5i apply opt on), skip Flush / WriteWords / OnXF —
   same safety argument as A107 Imm XF identical skip (pending geom already sees
   those XF bytes).
2. **BP**: when mask is full and shadow is valid with equal value (ordinary, or
   A134 TEV), return before `PrepareWord`.

## Stats

`A179-present: idxXfIdentSkip=… bpIdentFast=…`

## Opt-out

`SCR_A179_IDENT_FAST=0`

## Related

A178 DL vtx cache remains **default OFF** (rejected).
