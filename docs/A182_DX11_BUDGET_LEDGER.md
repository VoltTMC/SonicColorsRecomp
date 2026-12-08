# A182 — DX11 budget ledger (Vulkan-only)

## Goal

Print **per unique XFB** cost vs historical DX11 A4A so later phases attack ranked
exclusives, not more Flush sticky.

## A4A reference (RTX 3080, scale 3, `a2g`)

| Metric | DX11 A4A |
|--------|----------|
| Mid unique @ ~670 draws | **~60** |
| Flush CPU | **~2.1 ms** |
| Present | **~0.05 ms** |

## How to read

1. Run matched a5q/a2g with `SCR_A5A_PROF=1` (emits A5e/A162/A182-present).
2. Offline: `/usr/bin/python3 tools/a182_dx11_budget.py <run.log>`
3. Runtime: `A182-present:` line estimates flush/nest/bpOnBp **ms/XFB** using
   `drawsSubmitted / Perf_LastXfbDraws()`.

## Evidence

`out/a154_phase/s3_a182_a2g_prof.log` (RTX 3080, scale 3, a2g, PROF):

| Rank | Est ms/XFB | Bucket |
|------|------------|--------|
| 1 | ~9.3 | nest **bp** cat |
| 2 | ~7.7 | **bpOnBp** (EFB/TLUT) |
| 3 | ~7.2 | nest **dl** cat |
| 4 | ~3.7 | drawFlush (GPU fence; see A186) |
| 5 | ~2.1 | bpFlush |
| 6 | ~1.1 | Flush thinExec |

`presentWait` **0.0**. Mid≥60 gate: **FAIL** on PROF (overhead); noprof mid ~55–58.

## Phase ranking

1. nest **bp** / **dl** / **bpOnBp** (Phase 2)
2. Flush thinExec / miss assemble
3. Present wait — **off unique path** (A186)
