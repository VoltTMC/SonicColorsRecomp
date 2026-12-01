# A6b — Native Host Filesystem and Disc I/O

**Status:** implemented on `main` (post-PR consolidation)  
**Does not claim:** A5q visual sign-off. No GX/Vulkan changes.

## Goal

Reduce host I/O overhead under existing IOS FS / DI / disc HLE without changing guest-visible interfaces, error codes, DI completion ordering, CPK/AAX formats, or NAND fixtures.

## Findings (pre-change)

| Path | Behaviour | Cost |
|---|---|---|
| `Disc_ReadPartition` | `fseek` + `fread` per extent slice; shared `FILE*` cache | Seek races vs DI worker; small stdio buffers |
| `Disc_ReadRaw` | Same | Same |
| `NandFile::Load` | `istreambuf_iterator` whole-file copy | Per-char overhead on open |
| DI `ReadWorker` | Already async + ordered MQ completions | Keep as-is |

## Changes

1. **`runtime/ios/host_io.{h,cpp}`** — cached open with large `setvbuf` (`SCR_A6B_DISC_BUF_KB`, default 256); `HostIo_ReadAt` via `pread` (POSIX) / `ReadFile`+`OVERLAPPED` (Windows); sized `HostIo_ReadWhole`; opt-in stats (`SCR_A6B_IO_PROFILE=1`).
2. **`disc.cpp`** — uses host_io for partition/raw/host-file reads; guest FST/mod/override semantics unchanged.
3. **`dev_fs.cpp`** — NAND open loads via sized `ifstream::read` after `file_size`.
4. **`scr_a6b_host_io_test`** — open/cache, mid/partial/EOF, sequential, missing file, independent files, NAND atomic write still OK.

## Unchanged (by design)

- Guest FS/DI ioctl ABI and modelled DI latency (`ReadTicks`).
- Ordered single DI worker + `IOS_SendDelayedReply`.
- CPK/AAX bytes and host overrides.
- `out/a1b_nand` and user NAND trees (never deleted by this work).
- GX, Vulkan, AX timing, PAD, VI.

## How to profile

```bash
SCR_A6B_IO_PROFILE=1 SCR_A6B_DISC_BUF_KB=256 ./out/SonicColorsRecomp …
# dump: HostIo_DumpStats from a future hook, or run scr_a6b_host_io_test
```

## Tests

- `scr_a6b_host_io_test`
- `scr_nand_fs_test`
- Existing `scr_mods_test` (disc overlay; links `host_io.cpp`)
