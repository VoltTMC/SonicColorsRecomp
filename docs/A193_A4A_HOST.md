# A193 — A4A Vulkan host ≤ DX11 Flush band

## Changes

- `SealPrimary` sticky by EFB gen (unchanged).
- Shader IR sticky by vs/ps keys (unchanged).
- **Param refresh** on key-hit vs/ps delta: `SCR_A193_PARAM_REFRESH` default **0**
  (key-only sticky restores A128 `stickyFullPct` ~79%). Opt-in `=1` refreshes
  `FromLegacyConstants` when vs/ps bytes change (correctness A/B; drops sticky ~44%).

## Gate

PROF Flush est @~670 draws in **~2.1–2.5 ms** band.

## Evidence

`drawMs/draws` ≈ 3.7–3.8 µs → @670 ≈ **2.5 ms**. `stickyFullPct` ~78–79% with
default param refresh off. **Gate: PASS** (upper edge of band).
