# A129 — Descriptor bind skip (REJECTED)

## Candidate

Skip `vkCmdBindDescriptorSets` when set handle + dynamic offsets match the previous draw in the CB (`SCR_A129_DESC_BIND_SKIP`).

## Matched RTX 3080

| Metric | Baseline | After |
|---|---:|---:|
| descBindSkip | 0 | **~15k / ~2.4M draws (~0.6%)** |
| recMs | ~635 | ~627 (noise) |
| drawMs / unique_xfb | flat | flat |

XF slot changes keep dyn offs unique on most draws, so the skip rarely fires after A128 full sticky.

## Decision

**Reverted.** Evidence `out/a129_repro/`. Next: reduce XF upload volume or geom `copyMs`.
