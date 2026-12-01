#pragma once
// A6c — host-side AI/AX DMA → device sample conversion helpers.
// Guest AI DMA bytes stay big-endian R,L interleaved s16; host backends want
// little-endian L,R interleaved s16. Conversion is pure host work — AX/DSP HLE
// and AI DMA timing are unchanged.
#include <cstdint>
#include <cstddef>

struct AudioConvertStats
{
    uint64_t pushCalls = 0;
    uint64_t framesIn = 0;
    uint64_t framesOut = 0;
    uint64_t convertNs = 0;      // aggregate convert+volume wall time
    uint64_t copyBytes = 0;      // bytes written to host staging/submit buffers
    uint64_t stagingRealloc = 0; // vector capacity growth events (when tracked)
    uint64_t bufferPoolHits = 0;
    uint64_t bufferPoolMisses = 0;
    uint64_t underrunHints = 0;  // reported by backend when queue dry
    uint64_t dropHints = 0;      // reported when queue over-full (batch dropped)
};

// Convert `frames` of AI DMA (BE, R then L) into host interleaved LE L,R with volume.
// `dst` must hold at least frames*2 int16_t. Updates *peakIo with max(|L|,|R|) before volume.
void AudioConvert_AiBeToHostStereo(const uint8_t* src, uint32_t frames, int16_t* dst, float volume, int* peakIo);

// Same layout convert for mono speaker PCM already in host s16 (apply volume only).
void AudioConvert_ApplyVolumeMono(const int16_t* src, uint32_t samples, int16_t* dst, float volume);

const AudioConvertStats& AudioConvert_Stats();
void AudioConvert_ResetStats();
void AudioConvert_AddBackendHints(uint64_t underruns, uint64_t drops);
void AudioConvert_AddPoolEvent(bool hit);
void AudioConvert_AddStagingRealloc();
void AudioConvert_DumpStats(const char* tag);
bool AudioConvert_ProfileEnabled();
