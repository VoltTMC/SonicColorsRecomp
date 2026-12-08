# A174 — A163 geom-only: allow contentHash==0 tex sticky

## Problem

Matched a5q showed `A163-present: geomOnlyHit=0` for the entire run. `TryGeomOnlySticky`
rejected every used map with `contentHash == 0`, and the A121 warm path never stored
sticky for those binds. Tropical Resort textures often ship `contentHash==0`, so the
DX11-like geom-only early entry never armed.

## Change

1. Geom-only tex gate: reject EFB copies only; `contentHash==0` may reuse sticky when
   `key` + sampler match (if both sides have nonzero hash, still require equality).
2. A121 sticky warm/hit: same rule — store and hit sticky without requiring nonzero hash.

`SCR_A163_GEOM_ONLY_DRAW` unchanged (default ON). Program* match still required.

## Stats

Expect `geomOnlyPct` ≫ 0 on heavy TR. `A163-present` / unique_xfb in evidence logs.
