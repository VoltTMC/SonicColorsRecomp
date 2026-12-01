# A7q — Resource Lifetime Testing

**Target:** `scr_a7q_native_resource_lifetime_test`

## Coverage

- Generation / stale-handle detection
- All-slot fence retirement (present-fence alone insufficient)
- Recording (Reset-not-submitted) slots block destroy
- Cache eviction queues retire without immediate destroy; destroy exactly once
- Shared retain tables for one image identity
- Sealed `NativeDrawPacket::resourceRetains` after assemble
- Failed/unsealed retain validation

A5q `scr_a5q_texture_retirement_test` remains the original fence-model oracle; A7q hosts the shared `FenceEpochModel` library used by the native retain path.

## Runtime

Linux + Wine/MinGW. RTX 3080 `--vk-smoke` + gameplay counters `a7qRetain`, `a7qTexRetire*`, `a7qWaitAll` — no FPS claim. A5q outdoor visuals unsigned-off.
