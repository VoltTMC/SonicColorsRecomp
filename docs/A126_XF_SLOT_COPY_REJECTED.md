# A126 — XF slot copy opt (REJECTED)

## Candidate

Replace dual XF ring publish (`memcpy` payload + `memset` pad to both `dst` and `s_xfLastCpu`) with: refresh zero-padded CPU mirror, then one full 16 KiB `memcpy` to the ring (`SCR_A126_XF_SLOT_COPY_OPT`).

## Matched RTX 3080 (90 s TR1, post-A125)

Qualifying end-of-run (exclude `baseline_r2` softlock):

| Metric | Baseline slotCopy=0 | After slotCopy=1 |
|---|---:|---:|
| memcpyMs | ~632–667 | ~623–638 |
| xfMs | ~838–889 | ~836–859 |
| drawMs | ~3659–3958 | ~3720–3975 |
| unique_xfb | ~15.9 | ~14.9–15.9 |

No reliable net improvement — within run-to-run noise. Correctness gates were OK on qualifying after runs.

## Decision

**Reverted.** Default runtime remains A125 tip (`e807a28`). Evidence retained under `out/a126_repro/`.

## Next

Attack outdoor `copyMs` / `recMs` (~590 ms each) or XF upload *volume* (dedup still ~0), not slot-publish micro-shape.
