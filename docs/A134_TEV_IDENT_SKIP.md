# A134 — Identical TEV color/konst BP nop (default ON)

## Problem

A103 outdoor profile showed BP `0xE0–0xE7` (TEV color/konst) with millions of
`same=` writes that still took the Special path (Flush/Commit/OnBP) because A5b
only nops `GxBpClass::Ordinary`.

## Change

`SCR_A134_TEV_IDENT_SKIP` (default ON, opt-out `=0`):

- When `nv == old` and the register is `GxBpClass::Special` (`0xE0–0xE7`), treat as A5b nop.
- Triggers (`0x52` EFB, `0x65` TLUT, `0x66` TX_INVAL, PE token/finish) still fire on identical writes.

## Evidence (RTX 3080 outdoor)

| Metric | baseline | after |
|---|---:|---:|
| tevIdentNop | 0 | **~6.26M** |
| bpNop | ~9.2M | **~15.5M** |
| onBpCall | ~10.4M | **~4.13M** |
| unique_xfb | ~15.9 | ~15.9 |

Evidence `out/a134_repro/`. Tests `scr_a134_*`.
