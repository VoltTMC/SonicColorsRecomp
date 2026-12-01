# A7q — GPU Resource Retirement

**Baseline:** A7p `0e69a30` · extends A5q

## Rules (unchanged Sync / fences)

1. Evicting a cache entry queues the old `VkImage` (`s_texRetire` / `s_efbCopyRetire`) — it is **not** destroyed immediately.
2. Before destroy: wait **all** submitted, non-recording frame-slot fences (`WaitAllFrameFences`).
3. Never wait a fence that was `ResetFences`'d while its CB is still open (`s_frameFenceSubmitted` + `recording` guard).
4. Image views are destroyed with their `Img` (view before free via `DestroyImg` order).
5. Descriptor sticky/cache cleared on retire (invalidation ≠ image destroy timing beyond the queue).
6. Shutdown: `DeviceWaitIdle` → drain retire queues → destroy live caches.

## Counters

| Stat | Meaning |
|---|---|
| `texRetireQueued` / `texRetireDestroyed` | RAM tex deferred destroy |
| `efbRetireQueued` / `efbRetireDestroyed` | EFB-copy deferred destroy |
| `texGenerations` | Publish/replace generation watermark |
| `retireWaitAll` | `WaitAllFrameFences` invocations |
| `shutdownDrains` | Shutdown idle+drain |

## Host model

`NativeLifetime::FenceEpochModel` encodes the same all-slot completion rule for unit tests without a GPU.

## Measured (RTX 3080)

| Point | Counters |
|---|---|
| ~901 XFB | `a7qRetain=62960/0` `a7qTexRetireQ/D=0/0` `a7qTexGen=2` `unsup=0` |
| ~1501 XFB | `a7qTexRetireQ/D=101/101` `a7qWaitAll=101` (queued==destroyed) |

No FPS claim.
