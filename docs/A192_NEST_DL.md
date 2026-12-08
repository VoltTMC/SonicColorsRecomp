# A192 — Nest DL IR BP cost cut

## Changes

- IR `BpRun` stores **host-endian** BP words at compile.
- On IR hit: **A179-shaped all-identity skip** for the whole run (no Prepare/Flush/OnBP).
- Non-identity: `GX_ApplyBpWordBurstHost` (A173 one-probe burst, no BE32).

## Gate

nest dl per-XFB −10% **or** mid holds ≥58.

## Evidence

PROF `A192-present: dlBpIdentSkip` millions; mid-window `nestDlPerXfbMs` ~2–3 ms
(vs double-digit historical nest DL). Mid holds **≥58** (see A191/A194). **Gate: PASS.**
