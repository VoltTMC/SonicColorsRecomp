# A191 — Nest BP / OnBP → DX11 cheapness

## Changes (default on)

- **A188 BP gen-skip default OFF** under A190 — restores NativeBP mat/pipe gens so
  A140 Flush prep sticky can reuse full mat/pipe/keys (DX11 change-detect shape).
  `SCR_A188_BP_GEN_SKIP=1` opt-in (hurts mid under live Flush).
- **Empty EFB Flush skip** — `DoEFBCopy` only Flushes when `HasPendingDraw`.
- **Identical EFB→tex coalesce** (same GX frame, same ctl/src/size/dest, no clear).
- **CommitReg** skips `g_gx.bp` mirror on the hot path (`BP()` reads NativeBP).
- **A182 ledger** uses `a190A4ADraw` when sealed `drawsSubmitted` is zero.

Flags: `SCR_A191_NEST_BP` (default 1).

## Gate

nest bp+bpOnBp −15% **or** noprof mid med **≥ 58**.

## Evidence (RTX 3080, scale 3, noprof)

| Run | Mid (~650–900) | Heavy |
|-----|----------------|-------|
| A190 a2g | med **53.2** | ~19.5 |
| A194e a2g pooled (n=3) | med **58.1** (57.4–58.4) | ~19–20 |

`out/a154_phase/s3_a191*` / `s3_a194*`. **Gate ≥58: PASS.**
