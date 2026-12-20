# Release audit: changes since v0.5.6

**Date:** 2026-12-20
**Scope:** the 9 commits on `main` after `v0.5.6` (`58a8156`..`c008c5b`), 22 files with about 1,400 lines changed outside `generated/`. Also checked: test programs, the Windows (MinGW) build, unmerged branches and release defaults.
**Not covered:** the rest of the codebase (unchanged since v0.5.6), a full in-game playthrough, and the Linux container release build (`tools/build_linux_v3.sh`).

## Summary

| Area | Result |
|---|---|
| Correctness review | No definite bugs found. 1 gap to fix (locked-cache DMA, below), 3 risks to know about |
| Test programs (10) | All pass on Linux |
| Windows MinGW build | Builds and links (`out-windows/SonicColorsRecomp.exe`); not run on Windows |
| Unmerged work | Cutscene pacing fix (`claude/great-jennings-06869b`) merges cleanly but is not on `main` |

## Findings

### 1. Locked-cache DMA writes bypassed flush tracking — fixed

`runtime/cpu/cpu.cpp`, the `mtspr 923` (DMA_L) handler. A locked-cache → memory DMA (`memcpy(base + memAddr, base + lcAddr, len)`) writes guest RAM without calling `FlushTrack_MarkHostWrite`. The hash skip (`SCR_DL_HASH_SKIP`, on by default) relies on every write to a display list's memory being either a guest `dcbf`/`dcbst` or a marked host write. A display list (or the vertex data it hashes) that is filled by locked-cache DMA would keep its old hash, so a stale mesh would be drawn.

The flush-check run (208 M hashes, 0 misses) suggests the game does not do this in the areas played, but the check only covers what was played. The fix is one line: mark `memAddr, len` after the store-direction `memcpy`.

Other host writes into guest RAM were checked: disc (`dev_di`) and NAND (`dev_fs`) reads are marked; ES/TMD replies, the disc header and boot-time loads (`boot.cpp`) run before or apart from GX and do not hold display lists; ARAM DMA copies nothing (`dsp.cpp`); `runtime/debug/` replay tools are diagnostic only.

### 2. Display-list hash skip is new and on by default — risk

`runtime/gx/gx_dl_replay.cpp`, `runtime/gx/flush_track.*`. Verified by the check-only mode (0 misses) and by gameplay with no stale meshes reported. Remaining exposure: stages and modes not played during the check, and mods that write display-list memory in ways the game itself does not. Escape hatch for users: `SCR_DL_HASH_SKIP=0`. Consider mentioning it in the release notes' troubleshooting section.

Cost: `s_line` is 2.75 M 64-bit atomics (22 MB of zero-initialised static memory). Only touched pages count toward RSS; disc reads stamp lines across most of RAM over time, so expect up to ~22 MB more RSS.

### 3. Recompiler: CR bits in locals, unchecked float loads — risk, already played

`tools/recomp.py` (`f5019dd`, `58a8156`). CR bits are kept in a local `crl[32]` in 21,674 functions; float loads (`lfs`/`lfd`/`psq_l` with float GQRs) no longer check for MMIO. Reviewed the rules in `crl_finish`:
- Functions that write cr2–cr4, use `mfcr`/`mtcrf`, `sc`/`rfi`/traps, or are patched keep `ctx.cr`.
- Bits read are loaded at entry; cr logical ops and `mcrf` write through to `ctx.cr`; written bits are spilled before tail jumps.

The reasoning holds for ABI-conforming code. The remaining risk is hand-written assembly in the game or SDK that passes a volatile CR field across a call. That would show up as a wrong branch, not a crash. These changes have been in every test build since they landed.

An MMIO float *load* now segfaults instead of reading hardware. Nothing in the game is known to do this, and float *stores* keep the check (the gather pipe takes float writes).

### 4. Inline indirect-call fast path — reviewed, OK

`PPC_CALL_INDIRECT` now reads `g_ppcTable` directly. The table is a `std::vector` sized once in `Cpu_Init` and never resized, so the cached pointer stays valid. `Cpu_SetFunction` writes the same table. If the HOME-menu module range ever overlaps the main table, the fast path is disabled (`g_ppcTableBytes = 0`), so lookup order is preserved. Misses still go through `ppc_call_indirect` (trampolines, interpreter).

### 5. Renderer changes — reviewed, OK

- **VB/IB bound once** (`8f52910`): stride is always `sizeof(HostVertex)` and ring offsets are rounded to it, so `baseVertex = vbOff / stride` is exact. Cached bindings are cleared when buffers are recreated and in `InvalidateHostBindCache`. Retained draws use offset 0, as before.
- **EFB peek snapshot held mapped** (`1871165`): `EFB_Read32` takes `s_peekMutex`; the GX thread unmaps under the same lock before the slot is reused or released (`ResizeEfb`), and `EFBPeek_FrameEnd` skips a slot that is still mapped. Holding a D3D11 staging texture mapped across frames is valid.
- **Matrix-bank double buffer**: pointer swap replaces a copy; sizes use `sizeof(bankA)`. OK.
- **Block hash** (`block_hash.h`): only used for in-memory caches, never saved. OK.

### 6. Profiling code left in the build — OK

`GxStageRegion` costs a TLS read and a global flag check when `SCR_GX_STAGE_PROFILE` is off. `Sched_IdleWait` now reads the performance counter and updates two relaxed atomics on every idle wait; negligible.

## Builds and tests

| Check | Result |
|---|---|
| Linux (`build/linux-clang`) game build | OK (built this session) |
| `scr_*` test programs (10) | All pass: host IO, AX audio buffer, async asset IO, config, DL replay IR refresh, game UI assets, mods, NAND backup, NAND FS, release notes |
| Windows MinGW (`build/windows-mingw`) | Builds and links; not run on Windows. Two new warnings, harmless: `g_ppcTable` and `g_ppcTableBytes` are "initialized and declared extern" (cpu.cpp:25–26), the same pattern as existing globals |
| Linux release container (`tools/build_linux_v3.sh`) | Not run; required for the Linux release (a host CachyOS build needs AVX-512 and a new glibc) |

## Release checklist

1. ~~Fix finding 1 (locked-cache DMA mark).~~ Fixed: `cpu.cpp` now calls `FlushTrack_MarkHostWrite` after a DMA store.
2. Decide whether the cutscene pacing fix (`claude/great-jennings-06869b`, 2 commits: `ed03f5d`, `6bd7d2b`) ships. It merges cleanly. Gameplay at high unlocked frame rates with it has not been tested.
3. Play through a few stages, including one cutscene and one menu-heavy screen, on the release candidate; watch for stale or frozen geometry (hash skip) and wrong branches or behaviour (CR locals).
4. Build the Linux release with `tools/build_linux_v3.sh`, and the Windows package with the MinGW workflow.
5. Leave out of any package: `out-deck/` (354 MB), `wt-pre-a3s/`, `.cmake-root/`, `__cmake_systeminformation/`, `shot_*.bmp.json` (untracked files in the repository root).
