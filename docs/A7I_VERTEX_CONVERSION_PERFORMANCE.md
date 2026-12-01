# A7i — Vertex Conversion Performance

**Baseline (A7h, same class of workload):** `a7hInMiB=87.55` (HostVertex seal input), `a7hOutMiB=22.25` (packed out), `a7hPack≈72743`.

## Expected A7i effect

| Metric | A7h | A7i (Vulkan) |
|---|---|---|
| Intermediate `HostVertex[]` | Yes (~87 MiB class) | **Avoided** (`a7iAvoidMiB`) |
| Pack HostVertex→packed | Yes (`a7hPack`) | **No** on normal VK path (`a7iDirect` / `a7iSeal`) |
| Final packed bytes | ~22 MiB class | Same order (`a7iOutMiB` / seal out) |
| Extra ownership copy | Pack into arena | Indices only when pending-adopted |

Counters (XFB present log): `a7iDirect`, `a7iVerts`, `a7iOutMiB`, `a7iAvoidMiB`, `a7iSeal`, `a7iFail`, `a7iAbandon`. `a7hPack` should stay near 0 on the Vulkan path when direct seals succeed.

## Evidence (RTX 3080, 2026-12-01)

| Check | Result |
|---|---|
| `--vk-smoke` | 60 frames OK on RTX 3080 |
| ~35s unopt @ 901 XFB | `a7hPack=0`, `a7iDirect=99130`, `a7iVerts=590030`, `a7iOutMiB=19.01`, `a7iAvoidMiB=74.28`, `a7iSeal=70621`, `a7iFail=0`, `a7iAbandon=0`; `a7gUnique=8`; `unsup=0` |
| @ 1201 XFB (same run) | `a7iOutMiB=272.43`, `a7iAvoidMiB=884.75`, `a7hPack=0`, `a7iFail=0` |
| Units | `scr_a7i_direct_native_vertex_loader_test` + A7a–A7h PASS (Linux + Wine) |

Compared with A7h @ 901 XFB (`a7hInMiB=87.55` / `a7hOutMiB=22.25`): Vulkan no longer builds HostVertex arrays (`a7hPack=0`); avoided ~74 MiB of HostVertex at the 901 mark while sealed packed output stays the same order (~19 MiB). Workloads are not byte-identical frame-for-frame; treat as matched-class, not a lockstep A/B. No FPS speedup claimed. A5q outdoor visual sign-off remains open.
