# A127 — Descriptor full sticky via params hash (REJECTED)

## Candidate

Under A120 (no 1 KiB params bookkeeping) + A125 (DescCacheKey ignores xfOff), restore **full sticky** by hashing `VertexParams`+`FragmentParams` and skipping dynUbo serialize/alloc when views/samps + hash match (`SCR_A127_DESC_PARAM_HASH_STICKY`).

## Matched RTX 3080 (90 s TR1)

| Metric | Baseline paramHash=0 | After paramHash=1 |
|---|---:|---:|
| stickyFullPct | 0% | **~43.9%** |
| uboBulk | ~2.16M | **~1.21M (−44%)** |
| serMs | ~85 | **~43 (−49%)** |
| allocMs | ~174 | **~91 (−48%)** |
| descMs | ~470 | **~505 (worse)** |
| drawMs | ~3900 | ~3917 (noise) |
| unique_xfb | ~14.5 | ~14.7 (noise) |

Full sticky works, but hashing ~800 B params on the key-match path taxes `descMs` enough to cancel UBO savings. No reliable FPS/`drawMs` win.

## Decision

**Reverted.** Runtime remains A125 tip. Evidence `out/a127_repro/`.

## Next

Prefer cheaper identity than full param hash (e.g. sealed param generation), or attack `copyMs`/`xfMs` volume / `recMs`.
