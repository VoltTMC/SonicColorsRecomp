# A6d — Worker Ownership and Completion

## Request lifecycle

1. **Submit (game/sched thread):** `AsyncIoJob` owns `hostBuf` (sized to request). Optional `guestOutAddr` / `replyAddr` for DI. Assigned monotonic `seq ≥ 1`.
2. **Queue:** FIFO under mutex; reject if `queue.size() ≥ SCR_A6D_DI_QUEUE` (DI returns drive error).
3. **Worker:** Reads into `hostBuf` only. Sets `bytesReturned` / `result`. Never touches guest pointers.
4. **Ready:** Completed jobs stored in `s_ready[seq]`. `outOfOrderReady` increments when `seq ≠ deliverNext`.
5. **Poll (game/sched thread):** Deliver only while `s_ready` contains `deliverNext`; then `++deliverNext`. DI deliverer copies `hostBuf` → guest, then `IOS_SendDelayedReply`.
6. **Cancel:** Best-effort flag by seq; may already be running. Cancelled jobs still occupy their seq slot so order is preserved; DI reply is `DI_DRIVE_ERROR`.
7. **Shutdown:** Stop accepting work, join workers, clear queue/ready/cancel; no stale callbacks.

## Ownership table

| Buffer / handle | Owner | Worker access | Reclamation |
|---|---|---|---|
| `job.hostBuf` | Request (moved through queue → ready → poll) | Write fill | Destroyed after deliver / discard on shutdown |
| Guest `outAddr` | Guest / IOS request | **None** | Valid until IOS reply (game thread copy) |
| Disc `FILE*` via host_io cache | `host_io` + disc | Read-only `HostIo_ReadAt` after unlock | Cache lifetime; not closed by workers |
| Inflate `out` vector | Caller of `HostInflate` | N/A (sync helper) | Caller |

## Ordering invariants

- Guest-visible DI completions follow **submission sequence**, not worker finish order.
- Simulated drive latency (`readyTb`) still applied on the delayed-reply path.
- Error and cancel complete in the same ordered stream (no skipping ahead).
- NAND/`dev_fs` remains synchronous on the IOS path (no AsyncIo).

## Safety rules

- Do not pass raw guest RAM pointers into workers.
- Do not deliver guest completion outside `AsyncIo_Poll` + existing IOS/DI machinery.
- Peak memory ≈ `queueCap × typical read size` plus in-flight hostBufs; queue is bounded.
- `Disc_ReadPartition` holds `s_mutex` only for FST/override resolution; I/O runs unlocked so independent extents may overlap on host_io.
