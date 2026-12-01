# A6c — AX Host Audio Performance

## Measurement method

- **Convert microbench** (deterministic, no device): `scr_a6c_ax_audio_buffer_test` compares legacy per-sample `push_back` decode vs `AudioConvert_AiBeToHostStereo` for 320 frames × 2000 iters.
- **Aggregate counters:** `SCR_A6C_AUDIO_PROFILE=1` → `AudioConvert_DumpStats` (convertNs, copyBytes, staging realloc, pool hit/miss, underrun/drop hints).
- **Not measured in A6c:** full title/TR1 in-game AX CPU (requires interactive capture). Device callback duration remains owned by SDL/XAudio2.

AX HLE / AI DMA timing were **not** changed; guest Hz unchanged.

## Microbench (Linux clang RelWithDebInfo, this machine)

| Path | Total ns (320 fr × 2000) | Relative |
|---|---:|---:|
| Legacy push_back convert | 901461 | 1.0× |
| Bulk `AudioConvert_AiBeToHostStereo` | 512077 | **~1.8× faster** |

Frame cost in the unit-test profile dump: ~35 ns/frame convert+volume (small N; informational).

## Expected production effect

| Metric | Before (qualitative) | After |
|---|---|---|
| Intermediate copy count (host staging) | 1 write via N×`push_back` growth | 1 indexed write into reserved buffer |
| Staging reallocs after warm-up | occasional | tracked; capacity retained across `clear()` |
| Windows submit allocs | new `vector` per batch often | recycled via `s_freeBufs` (pool hits) |
| AX / AI timing | unchanged | unchanged |
| Batch / underrun / drop policy | 10 ms / 30 ms / >8 | unchanged |

## What was *not* the bottleneck

- `MusicMod_MixInto` is a no-op stub — zero mix CPU today.
- SDL/XAudio2 still copy into their own queues (unavoidable for device ownership).
- AX PB mixing in `ax.cpp` remains the guest-semantic heavy path and was left alone (correctness / timing).

## In-game stability checklist (manual)

With `SCR_A6C_AUDIO_PROFILE=1`:

1. Title/menu music — no new underrun spikes in status / dump.
2. Tropical Resort — SFX + music together.
3. Sustained play ≥2 minutes — dropHints should not climb vs prior build under same load.

Exact device latency is OS/driver dependent; A6c does not retune buffer depth.

## Remaining opportunities (later milestones)

- Optional host ring feeding a dedicated audio consumer thread **only** if mutex contention on PushDSP is measured.
- SIMD BE decode if convertNs shows up in whole-process profiles.
- MusicMod host decode path when MixInto is re-enabled (out of A6c scope).
