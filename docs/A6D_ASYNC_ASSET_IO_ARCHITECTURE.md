# A6d — Asynchronous Asset I/O Architecture

**Base:** `origin/main` @ A6c (`7e98fc0`)  
**Scope:** Bounded host workers for independent disc/host reads; ordered guest-visible DI completion; host staging (no worker writes to guest RAM). CPK/AAX formats and guest decompress DOL paths unchanged.

## Audit summary (request → availability)

| Asset path | Entry | Host read | Decompress | Completion |
|---|---|---|---|---|
| Disc partition / FST file | Guest DI ioctl → `dev_di.cpp` | A6b `HostIo_ReadAt` via `Disc_ReadPartition` / raw | Guest DOL (CPK/AAX etc.) — **Class C** | IOS delayed reply (MQ) |
| NAND / `/dev/fs` | `dev_fs.cpp` | Sized open / `host_io` | N/A (raw bytes) | Sync IOS reply |
| Host overrides / mods | `disc.cpp` overlay resolve | Same as partition slices | Guest | Same DI path |
| Host zlib helper | `HostInflate` / `HostDeflate` | N/A | zlib on caller thread | Sync API (tests / future tooling) |

### Classification

| Class | Examples | A6d action |
|---|---|---|
| **A — Safe async** | Independent DI partition/raw reads with explicit MQ completion | Multi-worker `AsyncIo_*` + seq-ordered delivery |
| **B — Conditional** | Overlapping disc extents that share one host FILE* | Resolve under `s_mutex`, unlock during `HostIo_ReadAt` (overlap OK; guest order still A) |
| **C — Sync** | Guest CPK/AAX inflate inside recompiled DOL; FS open/stat; path resolve under lock | Unchanged |

DI was already asynchronously modelled (single worker). A6d replaces that with a **bounded pool** (default 2, max 4) while preserving submission-order guest notifications.

## Control flow

```
Guest DI read ioctl
  → QueueRead (dev_di): allocate hostBuf[len], Submit(seq)
  → AsyncIo workers: Disc_Read* / HostIo into hostBuf
  → ready map keyed by seq
  → Sched poll hook DeliverReadCompletions:
       Poll in-order → memcpy hostBuf → guest outAddr → IOS_SendDelayedReply
```

Workers never: run PPC, touch GX, write guest RAM, or send IOS replies.

## Environment

| Variable | Default | Meaning |
|---|---|---|
| `SCR_A6D_DI_WORKERS` | `2` | Worker count (clamped 1–4) |
| `SCR_A6D_DI_QUEUE` | `64` | Max queued+in-flight submits before reject |
| `SCR_A6D_IO_PROFILE` | off | Aggregate counters (`AsyncIo_DumpStats`) |

## Files

- `runtime/ios/async_io.{h,cpp}` — pool, submit/cancel/poll/shutdown, stats
- `runtime/ios/dev_di.cpp` — DI → AsyncIo + ordered host→guest copy
- `runtime/ios/disc.cpp` — slice resolve under lock; unlocked `HostIo_ReadAt`
- `runtime/ios/host_inflate.{h,cpp}` — zlib inflate/deflate helper
- `tools/a6d_async_asset_io_test/` — `scr_a6d_async_asset_io_test`

## Related docs

- `docs/A6D_WORKER_OWNERSHIP_AND_COMPLETION.md`
- `docs/A6D_ASSET_LOADING_PERFORMANCE.md`
- `docs/A6B_HOST_FILESYSTEM_AND_DISC_IO.md`
