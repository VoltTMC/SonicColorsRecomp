# Codebase audit — 20 December 2026 (runtime, static analysis and input handling)

**Date:** 2026-12-20, at `2ce5478` (`main`)
**Scope:** `runtime/` (about 100,000 lines, 498 compiled files). The recent GX, CPU and recompiler changes are covered separately in `docs/RELEASE_AUDIT_NEXT.md`; the earlier bug audits are in `docs/CODEBASE_AUDIT.md`.

## Method

1. **Static analysis:** clang-tidy 23 (`bugprone-*` and `clang-analyzer-*`) over every runtime file in `build/linux-clang/compile_commands.json`. Noise-only checks were turned off. The remaining warnings were triaged by hand.
2. **Manual review** of the code that handles input from outside the program:
   - guest file paths → host files (`ios/dev_fs.cpp`);
   - the updater (`ui/update_check.cpp`, `net/`);
   - mod archive extraction (`mods/mod_install.cpp`);
   - decompression (`ios/host_inflate.cpp`);
   - disc FST parsing (`ios/disc.cpp`).

**Not covered:**
- `runtime/debug/` (19,000 lines of diagnostics, off in normal play), except to triage its clang-tidy hits;
- the Vulkan backend (off by default);
- the generated guest code;
- a line-by-line review of the renderer and audio code;
- a race (thread-safety) review.
Static analysis cannot find races or most logic errors. A sanitizer play session (below) is the best next step for those.

## Findings

No crash or data-loss bug was found that normal play can reach. All of the following are latent: they need malformed input or unusual guest behaviour.

| # | Where | Problem | Severity |
|---|---|---|---|
| 1 | `ios/dev_fs.cpp`, ReadDir (ioctlv 0x04) | `r.in[1]`, `r.io[0]` and `r.io[1]` are read without checking the vector sizes. The only size check covers the 1-in/1-out count query; any other shape indexes past the end (undefined behaviour). | Low. **Fixed:** returns `FS_EINVAL` unless there are at least 2 in and 2 out vectors |
| 2 | `ios/dev_fs.cpp`, `HostPath`/`ValidPath` | Only `..` is rejected. On Windows a guest path such as `/C:/x` becomes an absolute path that `operator/` lets replace the NAND root, so a file could be created or deleted outside the NAND folder. Backslashes are not rejected either. | Low. **Fixed:** `ValidPath` also rejects `:` and `\` |
| 3 | `ios/disc.cpp:113–129`, FST walk | No bounds checks: the entry count, string offsets and directory end indices are trusted, and `dirStack.back()` can run on an empty stack. A corrupt `fst.bin` crashes instead of reporting an error. | Low. **Fixed:** the walk checks the entry count, name offsets and termination, names and directory ranges, and logs an error and fails `Disc_Open` instead |
| 4 | `ios/host_inflate.cpp` | A stream whose output is exactly `maxOut` bytes fails when zlib needs one more call to report the end. | Very low |
| 5 | `ios/dev_fs.cpp`, NAND `Read`/`Write` | The guest address and size go to `memcpy` through `PhysPtr` with no range check. | Low: trusted guest |
| 6 | `gx/native_render.cpp`, `gx/renderer.cpp:2067` | `memcmp` on `VSConstants`/`PSConstants`, which may contain padding. Uninitialised padding can only make a comparison fail, so the cost is an extra constant upload; output is never wrong. | Performance only |

### Triaged and dismissed

- **"Value never read"** for `load` in `ui/mods_ui.cpp` (Try again / Reload): false positive. A destructor reads it through a reference.
- **`memset` of `g_gx` and the native-render structs:** plain data with default member initialisers. Safe.
- **"Unintended semicolon"** in `ui/launcher.cpp:305` and `ui/settings_ui.cpp:757`: intentional empty statements, commented as such.
- **Stream warnings** in `install.cpp`, `verify.cpp`, `sha256.cpp` and `md5.cpp`: the analyzer cannot see the `while (read > 0)` loop structure. Not bugs.
- **`gx/gx_fifo.cpp:584`:** `payloadChanged` is overwritten with `true` right after it is computed. Harmless dead code; the flag is meant to be conservative.
- **Signed bitwise (about 1,300), `atoi`, D3D11 enum zero-initialisation, switch defaults, rounding:** style, no effect.

### Reviewed and sound

- **Mod archive extraction:** skips `..` and drive/stream parts, links and devices; caps entries and unpacked size; rejects encrypted archives; does not use libarchive's "all formats" mode (which would read host files).
- **Updater:** https-only and size-capped; checks the asset's SHA-256 against GitHub's digest when one is listed, plus zip/AppImage structure; sanitises the file name.
- **NAND file writes:** written to a temporary file, then renamed into place; the rename recovers a `.hold` file left by a crash.

## Recommended next steps

1. ~~Fix findings 1 and 2.~~ Done, with finding 3.
2. **Sanitizer play session:** build with `-fsanitize=address,undefined` and play two or three stages. This finds the memory and undefined-behaviour bugs static analysis misses, in the code that actually runs. A ThreadSanitizer build would do the same for races between the guest, GX and audio threads, but it is much slower and may not reach playable speed.
