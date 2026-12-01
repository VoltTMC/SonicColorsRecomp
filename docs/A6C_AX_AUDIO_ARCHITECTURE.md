# A6c — AX Audio Architecture (host path)

**Base:** `origin/main` @ A6b (`9786a15`)  
**Scope:** Host buffer / convert path only. AX HLE, DSP mailbox, AI DMA timing unchanged.  
**Not claimed:** A5q visual sign-off.

## Production data flow

```
Recompiled game → AX SDK / DSP mailbox
  → AX_ProcessCommandList (runtime/audio/ax.cpp)
  → guest LR / WM sample buffers in MEM (BE)
  → AI DMA (runtime/hw/dsp.cpp AIDmaEvent)
  → AudioOut_PushDSP(BE interleaved R,L s16, sampleRate)
  → host convert + volume (audio_convert) → staging
  → MusicMod_MixInto (currently no-op stub)
  → Linux: SDL3 AudioStream → PipeWire/Pulse/ALSA
     Windows: XAudio2 source voice → WASAPI
```

Wii Remote speaker path (separate):

```
WPAD speaker ADPCM decode → AudioOut_PushSpeaker(mono s16 @ 6 kHz)
  → volume → SDL stream / XAudio2 mono voice
```

## Stage table

| Stage | Format in | Format out | Rate | Threads | Copies |
|---|---|---|---|---|---|
| AX cmdlist / PB mix | Guest PB | Guest BE PCM in MEM | 32 kHz typical | Guest fiber / HW event | Guest↔host endian for PB fields |
| AI DMA complete | Guest BE stereo R,L | same bytes | AI rate | Sched event → PushDSP | 0 (pointer into guest RAM) |
| `AudioConvert_AiBeToHostStereo` | BE R,L | LE L,R + volume | same | Caller (game/sched) | **1 write** into staging |
| Staging → device | LE L,R | device | same (+ SDL resample if device differs) | Caller holds mutex; SDL/XAudio consume async | SDL copies into stream; XAudio2 keeps submit buffer until played |
| Device callback | — | — | device | Audio thread (SDL/WASAPI) | Backend-owned |

## Guest compatibility (must keep)

- AI DMA length / enable / sample-rate register behaviour (`dsp.cpp`).
- Deadline-based `s_aiNextTb` scheduling (avoids accumulating underruns).
- AX command ordering, PB layout variants, DSP_SYNC mail.
- PushDSP batching: 10 ms batches, 30 ms cushion after underrun, drop if >8 batches queued.
- Master / speaker volume scales; suspend on focus loss.

## Host-native boundary

Everything **after** `AudioOut_PushDSP` / `PushSpeaker` is host-owned. Guest RAM is **not** used as a device buffer — PushDSP copies out under the audio mutex before returning, so AI can reuse the DMA buffer safely.
