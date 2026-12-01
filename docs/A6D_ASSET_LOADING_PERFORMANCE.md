# A6d — Asset Loading Performance

## Methodology

- Aggregate counters only (`SCR_A6D_IO_PROFILE=1`); no per-request logs.
- Unit microbench: `scr_a6d_async_asset_io_test` (temp dir fixtures; no NAND/ISO).
- In-game stage/startup wall times remain dominated by guest DOL + GX; A6d measures **host read overlap** and **ordered delivery hold**, not “worker wall time = faster boot”.

## Counters (`AsyncIoStats`)

| Field | Meaning |
|---|---|
| `submitted` / `completed` / `cancelled` / `rejectedFull` | Lifecycle |
| `bytesRead` / `readNs` | Worker `HostIo` / disc fill time |
| `hostCopyNs` | Game-thread host→guest memcpy |
| `peakQueue` / `peakOutstanding` | Bound pressure |
| `outOfOrderReady` | Finished ahead of seq head (held) |
| `workers` | Pool size |

## Microbench (Linux clang, warm cache)

Concurrent HostFile: large (~1 MiB) + small overlapping submits; workers=2.

| Metric | Observed (representative) |
|---|---:|
| Submits | 8 |
| Completions | 8 |
| Cancel | 1 |
| Bytes | ~1.06 MiB |
| `readNs` | ~0.6–0.9 ms aggregate worker I/O |
| `oooReady` | 2 (small finished before large; held for order) |
| Peak queue / outstanding | 2 |

Evidence that finish-order ≠ delivery-order: `oooReady > 0` with all guest-visible Poll deliveries still sequential by `seq`.

## Copy model

| Stage | Pre-A6d (single DI worker) | A6d |
|---|---|---|
| Disc → host | Into guest via worker (unsafe if UAF) / single threaded | Into owned `hostBuf` |
| Host → guest | N/A or same | One memcpy on poll thread |
| Intermediate staging beyond hostBuf | Avoided for DI | Same |

Extra hostBuf copy is intentional for lifetime safety; not removed when guest destination cannot be proven exclusive.

## Decompression

Guest CPK/AAX inflate remains in recompiled DOL (**Class C**). Host `HostInflate` is zlib for tests/tooling; not wired as a game asset path. SIMD replacements not pursued (no measured DOL-side host offload candidate without ABI change).

## Remaining sync / guest wait

- Guest still blocks on IOS MQ / DI reply semantics (unchanged ABI).
- NAND/`dev_fs` open/read stay synchronous.
- Useful overlap: concurrent disc extents while an earlier DI reply is still pending timebase delay; guest progress improves only when the recompiled code issues overlapping DI ops.

## In-game note

Full title→TR1 stage-load wall clocks were not re-baselined as an A6d claim. Use `SCR_A6D_IO_PROFILE=1` during load if comparing worker utilisation; do not attribute A5q visual defects to A6d.
