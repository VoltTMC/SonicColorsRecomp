# Codebase audit — 21 December 2026 (follow-up)

**Date:** 2026-12-21, at `deac1fd` (`main`) plus the uncommitted working tree.
**Builds on:** `docs/CODEBASE_AUDIT_2026-12-20.md` (static analysis, input handling) and `docs/RELEASE_AUDIT_NEXT.md` (GX, CPU, recompiler). Those findings are not repeated here.

**Scope:**
- the uncommitted changes: frame-rate setting retired (always unlocked), FPS cap with an "Uncapped" choice, window-size setting removed, Windows audio cushion and drift control, the queue-depth stat, and the new Big Chaser punch clock;
- today's three 60 FPS commits (`laser_cancel_60.cpp`, `path_resync_60.cpp`, `launch_arc_60.cpp`, `bigchaser_60.cpp`);
- the background threads the runtime starts, checked for data shared with the UI or game thread without a lock;
- every `scr_*_test` program.

**Not covered:** a line-by-line review of the renderer and the guest scheduler, the Vulkan backend, and a sanitizer run (still the best next step, see the 20 December audit).

## Builds and tests

| Check | Result |
|---|---|
| Game build (`build/linux-clang`, with the uncommitted changes) | OK, no warnings |
| Test programs | At the start: 50 of 71 listed targets built and passed; 21 (plus the 3 `scr_a7e_*` facade tests) did not link (finding 2) |
| | After the fixes: **all 73 build and pass** |

## Findings

| # | Where | Problem | Severity |
|---|---|---|---|
| 1 | `ui/launcher.cpp:166–177` | **Data race.** The "Check files" thread writes `st.status` and the `std::string` `st.problem` while the UI thread reads them every frame (`launcher.cpp:324–328`, `449`, `457`, `466`). `verifyResult` is safe: it is read only after `verifying` (atomic) is false. `status`/`problem` are read without waiting for that. When the full check finds damage, the UI can read `problem` while it is being reassigned: garbage text or a crash. | Medium (only after a full check that finds a damaged file). **Fixed:** the worker writes `verifyStatus`/`verifyProblem`, and the UI thread copies them into `status`/`problem` (`CollectVerify`) once `verifying` is false. The worker also takes a copy of `st.data` |
| 2 | `CMakeLists.txt` test targets | 21 test programs fail to link: the 19 `scr_a7*_*` native-render tests (undefined `GfxNative_GxImmediateEnabled`, `GfxNative_NoteA187LiveDraw`, `GfxNative_ImmediateFlushEnabled`, `GfxNative_PipeThinRefreshEnabled`), `scr_music_manifest_test` (`Platform_LauncherDataDir`) and `scr_platform_test` (`MusicDeps_ApplyEnv`). The runtime gained dependencies that these tests' source lists do not include. Coverage of the native-render path is silently gone. | Medium (tests only). **Fixed:** shared stubs in `tools/test_stubs/` (flags follow the game's defaults and environment switches) and two missing stubs in the music-manifest and platform tests. Re-linking showed two more problems, below |
| 2a | `gx/native_render.cpp`, `StickyPipeMatches` | The pipeline reuse cache (A111) matched on `pipelineSnap` even when it is unsealed. Then the seal takes blend, depth and cull from the batch's own fields (`SnapshotFromLegacyBatch`), which the compare cannot see, so a draw could reuse the previous draw's pipeline with the wrong blend/depth state. The game always captures the snapshot at Flush, so play was not affected; `scr_a7k_native_pipeline_test` was. | Low. **Fixed:** an unsealed snapshot never matches the cache |
| 2b | `scr_a7a`, `a7l`, `a7q`, `a7s`, `a7t` tests | They check the sealed `SubmitDraw` contract. The game no longer takes that path for D3D11 draws: A190 forces the immediate path on (`gfx_direct.cpp`, `s_a187Immediate = 1`). With the game's flags they fail; with A181/A187 off they pass. | Test coverage. They now build with `SCR_TEST_SEALED_SUBMIT`, which turns those two paths off, and say so in `CMakeLists.txt`. **The immediate draw path the game uses has no unit test** |
| 3 | Uncommitted: `config.cpp`, `settings_model.cpp`, `recomplauncher.json` | **Behaviour change for every existing user.** `frame_rate` is now ignored, so a config saying `frame_rate = 30` runs unlocked with a variable timestep. The "30" FPS-limit choice is not the same as the original: it is the variable timestep capped at 30, and a frame longer than 1/30 s is clamped (`kVarDtMax`), so the game runs slow instead of keeping 30 FPS game time. The original fixed 30 FPS step is now only reachable with `--fps 30`. | Design risk: decide on purpose; mention in the release notes. Any gimmick not yet in `docs/FRAME_RATE.md`'s fix list now affects everyone |
| 4 | Uncommitted: `perf.cpp` (`kUncappedHz = 1000`, `kVarDtMin = 1/1050`) | "Uncapped" lets the guest step at up to 1,000 Hz. Every 60 FPS fix in `docs/FRAME_RATE.md` was measured at 480 FPS or below (Big Chaser at 300/480, Cyan Laser at 250, path re-sync at 480). Fixes that scale by `(1/30) / dt` (path re-sync: search range up to ~66× the step) have not been tried at 1/1000 s. The comment above `kMaxUnlockedHz` (`perf.cpp:96–97`) still says the loop never runs above it, which is no longer true. | Low–medium: test Aquarium Park Act 4 and Planet Wisp Act 4 uncapped on a fast machine before shipping. Update the comment |
| 5 | `debug/launch_arc_60.cpp` | The launch arm lasts until gravity starts or keep time + 0.5 s. If Sonic lands during the keep time and jumps within that window, the first gravity step of that ordinary jump gets the a × (1/30 − dt) / 2 correction, against the stated "ordinary jumps are unchanged". The effect is one small velocity nudge. | Low. Fix: clear `s_arm` when the body lands (or when the keep flag is cleared without an air step) |
| 6 | `debug/laser_cancel_60.cpp` | A held cancel is only dropped in `LaserCancel_AfterPosture` or by a fresh 0x6023. If the laser ends another way and a new Cyan Laser starts within 0.25 s, the held cancel applies to the new laser after 1/20 s of flight. | Very low (needs two lasers 0.25 s apart) |
| 7 | Uncommitted: `platform/win32/audio_out.cpp` | Reviewed: priming, restart at 3 buffers and ±0.5 % drift control are sound; XAudio2's default `MaxFrequencyRatio` (2.0) allows the ratio change. One side effect: after `AudioOut_SetSuspended(true)`, pushes stop, the voice drains, and the first push after resuming counts an underrun and re-primes. Correct playback, but `underruns` in the status line goes up on every suspend. Not run on Windows. | Diagnostics only |
| 8 | Status-line counters (`g_audioQueueMinMs`, `g_audioUnderruns`, …) | Plain `int`s written by the audio push path and read and reset by the watchdog thread. A data race by the language rules; in practice a lost count. The new `g_audioQueueMinMs` follows the existing pattern. | Diagnostics only |
| 9 | `ios/nand_autosave.cpp` | The backup thread copies the NAND tree while the game may be writing to it. The 2 s debounce makes a mixed backup (one file old, one new) unlikely but possible if the game saves again during the copy. Each file itself is whole: saves are written to a temporary file and renamed. | Low |

### Reviewed and sound

- **Big Chaser punch clock (uncommitted):** marks start at `lastK = -1` with `elapsed < kPhase`, so no hit test runs before the first mark. The bone matrix is restored after each callback. The saved pose is cleared whenever the clock is off.
- **Path re-sync (`path_resync_60.cpp`):** a zero step gives range 0, and the game's own `max(…, 1)` still applies. The Cyan Laser call site is excluded by return address.
- **HD texture loader (`gx/hires.cpp`):** queue and results under one mutex; uploads are budgeted per frame; entries evicted while loading are skipped.
- **Updater download thread:** state passed by value; file name sanitised; size and SHA-256 checked before the file is offered.
- **Locked-cache DMA, TLUT load, disc read completion:** bounds and flush tracking as described in the earlier audits.
- **Config:** old `frame_rate` lines in configs and video profiles are skipped without error; `host_fps_cap = -1` round-trips (`scr_config_test`).

## Suggested order

1. ~~Fix finding 1.~~ Done.
2. ~~Re-link the test programs (finding 2).~~ Done, with 2a. Consider a unit test for the A190 immediate path (2b).
3. Before release: decide finding 3 and add a release-notes line, and play the gimmick stages uncapped (finding 4).
4. Findings 5–9 can wait.
