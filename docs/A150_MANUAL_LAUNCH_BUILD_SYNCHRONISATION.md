# A150 — Manual launcher build identity

`./out/SonicColorsRecomp --data game/SNCP8P` is the manual-play command. It does not start a second executable. `--data` only selects the extracted game tree. The process is that binary, and it loads `out/libSDL3.so` from the same directory via the link RPATH.

## Why it looked stale

Two Linux build trees both link that one path:

| Tree | How it is configured | What went wrong |
|---|---|---|
| `build/linux-clang` | `cmake --preset linux-clang` | The documented Ninja build. This is the manual-play tree. |
| `build/` | an older `cmake -S . -B build` (Unix Makefiles) | Incremental links also write `out/SonicColorsRecomp`. |

Whichever tree linked last replaced the binary. On 2026-12-07 the Makefile tree's `scr_version.cpp` was still `v0.4.0-152-gb9d62ce-dirty` while `HEAD` was `4d35ea0`. The version file was produced by an `add_custom_target` that is not a dependency of the version object, so a later commit did not relink the string the window title shows. The window then said `b9d62ce` even when other objects had been rebuilt, or an older tree's link overwrote a newer `out/SonicColorsRecomp`.

`generated/` is gitignored. Host overrides (`SelectThread`, `OSWakeupThread`, `OSSetThreadPriority`, `OSChangeThreadPriority`) run only if the generated forwarders call `ovr_*`. A configure now warns when a `PPC_OVERRIDE` has no forwarder.

## What changed

`tools/version.cmake` records the git describe, CMake build type, binary directory, UTC time, and source directory. The version object depends on `.git/HEAD` and `.git/index`, so a commit rebuilds it before the next link. Startup logs that identity and the effective A144/A145/A148/A147 defaults. If `git describe` of the source tree differs from the baked version, the log warns and names the rebuild command.

Defaults stay as they were: those four switches are on unless the environment value is `0`.

## Manual-play build

```bash
cmake --preset linux-clang
cmake --build --preset linux-clang --target SonicColorsRecomp
./out/SonicColorsRecomp --version
./out/SonicColorsRecomp --data game/SNCP8P
```

`out/SonicColorsRecomp` is the binary. Do not treat `build/` (the Makefile tree) as a second manual-play output; it writes the same path and can replace a newer preset link. `out-windows/SonicColorsRecomp.exe` is the MinGW cross build, not the Linux launcher.

Confirm the running process with the startup lines `build:` and `build defaults:`. A mismatch with the checkout is `build: this executable is … but … is …`.

## Checks

Linux preset build of `SonicColorsRecomp`. `./out/SonicColorsRecomp --version` prints the describe of the commit that was built. A short `--data game/SNCP8P` launch logs the identity, the four defaults as `on`, and reaches the launcher. `ldd` resolves `libSDL3.so.0` to `out/libSDL3.so.0`. `scr_a143_mtmsr_inline_test`, `scr_a144_guest_sched_test`, `scr_a145_select_thread_test`, `scr_a147_device_lost_latch_test`, and `scr_a148_thread_priority_test` pass. CTest still has no tests registered.

Unverified: a full play-through from the launcher, and the native Windows binary.
