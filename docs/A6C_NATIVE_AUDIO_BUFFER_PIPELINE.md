# A6c — Native Audio Buffer Pipeline

## Ownership model

```
Producer (guest sched / AI DMA event)
  └─ AudioOut_PushDSP holds s_audioMutex / s_audioMu
       └─ writes staging (pre-reserved vector)
            └─ on batch ready:
                 Linux: SDL_PutAudioStreamData copies samples into SDL queue; staging.clear() (capacity kept)
                 Windows: move staging into s_inFlight submit buffer; XAudio2 reads until BufferQueued drops;
                          completed buffers return to s_freeBufs pool (A6c)
```

**Rules**

1. Device never reads guest RAM.
2. Device never reads a buffer while PushDSP still writes it (mutex + move/copy before unlock path).
3. No unbounded queues: staging drops when device queue > 8 batches; free-pool capped at 16.
4. No allocation in a device callback (we do not use a custom SDL callback — SDL stream / XAudio2 owns device I/O).
5. Shutdown / device recreate destroys streams/voices then clears staging and recycles in-flight buffers.

## Implemented optimisations

| Change | Where | Effect |
|---|---|---|
| Bulk BE→LE convert + volume | `audio_convert.cpp` shared by Linux/Win | Removes per-sample `push_back`; single indexed write |
| Staging `resize` + capacity reuse | both `audio_out.cpp` | Avoids allocator churn after warm-up |
| XAudio2 submit buffer pool | `win32/audio_out.cpp` | Recycles completed vectors (`s_freeBufs`) |
| Aggregate profile counters | `SCR_A6C_AUDIO_PROFILE=1` | convertNs, copyBytes, pool hits, underrun/drop hints — **not** per-sample logs |

## Ring helper

`runtime/audio/audio_ring.h` — bounded SPSC sample ring for unit tests and as the documented ownership pattern. Not wired into the live SDL/XAudio2 path (those backends already provide device queues).

## Explicitly unchanged

- AX HLE, DSP mail, AI DMA timing / VI / guest Hz.
- Batch thresholds (10 ms / 30 ms cushion / drop >8).
- MusicMod stub behaviour.
- Sample format (host s16 LE stereo) and channel order after convert.
