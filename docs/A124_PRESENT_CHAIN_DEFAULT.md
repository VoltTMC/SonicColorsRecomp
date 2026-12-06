# A124 — Safe present chain default-on

## Summary

Post-A123 outdoor TR still spent seconds of wall time in `drawFlushMs` (CPU waits the draw fence before present). A4m already had a **safe** present chain (record present while GPU draws, then fence-join before Acquire/Submit) behind opt-in `SCR_A4M_PRESENT_CHAIN`. A124 makes that path **default on**.

Default-on: `SCR_A124_PRESENT_CHAIN` (`=0` restores wait-before-record). Full async (`SCR_A4N_PRESENT_ASYNC=1`) remains opt-in and hang-prone outdoors.

## Change

| | Pre-A124 | A124 |
|---|---|---|
| Safe chain (record overlap + draw-fence join) | Opt-in `SCR_A4M_PRESENT_CHAIN` | **Default on** |
| Wait-before-record | Default | `SCR_A124_PRESENT_CHAIN=0` |
| Full async sem chain | Opt-in (unchanged) | unchanged |

No change to guest VI timing, XFB content, or A7r Sync Record→Execute for draws.

## Tests

- `scr_a124_present_chain_test` — default on; `=0` off; async implies chain
- `scr_a124_defaults_on_test`

Linux regression: **234/234 OK**. MinGW + Wine focused OK.

## Matched RTX 3080 results (90 s TR1)

Qualifying runs only (`unique_xfb>0`, no A100-stall). Baseline softlocked 2/3; after completed 3/3.

| Metric | Baseline r1 (chain=0) | After mean (chain=1, n=3) |
|---|---:|---:|
| late `unique_xfb` | 15.9 | ~15.7 |
| `drawFlushMs` | 5167 | ~4400 (noisy) |
| `presentWaitMs` | 1344 | ~1228 |
| `DEVICE_LOST` | no | no |
| A100 softlock | — (r2/r3 stalled) | **0/3** |

**No reliable FPS win** over the single good baseline. Primary claim: safe present chain is normal-runtime default; outdoor softlock rate improved in this sample (not a softlock fix claim). **Not** 60 FPS acceptance.

Gates: `unsup=0` on after runs; no `DEVICE_LOST`. VI/XFB softlock still intermittent on wait-before-record path.

## Remaining bottlenecks (after_r1 end-of-run)

| Component | ms |
|---|---:|
| `drawMs` | ~4104 |
| `xfMs` | ~860 |
| `descMs` | ~715 (`stickyFull=0` under A120; miss-heavy) |
| `copyMs` | ~545 (`a7bGeomReuse=0`) |
| `recMs` | ~532 |
| `drawFlushMs` (present fence) | ~5496 wall |

Next: reduce outdoor draw CPU (XF upload volume / geom copy / desc miss).

## Evidence

`out/a124_repro/` — `MEASURE.md`, `COMPARE.txt`, `baseline_r*`, `after_r*`, regression/mingw/wine logs.
