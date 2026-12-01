#include "audio_convert.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstdio>

namespace
{
AudioConvertStats s_stats;
std::atomic<bool> s_prof{ false };
std::atomic<bool> s_profInited{ false };

void EnsureProf()
{
    if (s_profInited.load(std::memory_order_relaxed)) return;
    bool want = false;
    if (const char* e = std::getenv("SCR_A6C_AUDIO_PROFILE"))
        want = e[0] && e[0] != '0';
    s_prof.store(want, std::memory_order_relaxed);
    s_profInited.store(true, std::memory_order_relaxed);
}
}   // namespace

bool AudioConvert_ProfileEnabled()
{
    EnsureProf();
    return s_prof.load(std::memory_order_relaxed);
}

void AudioConvert_AiBeToHostStereo(const uint8_t* src, uint32_t frames, int16_t* dst, float volume, int* peakIo)
{
    EnsureProf();
    const bool prof = AudioConvert_ProfileEnabled();
    using clock = std::chrono::steady_clock;
    clock::time_point t0;
    if (prof) t0 = clock::now();

    int peak = peakIo ? *peakIo : 0;
    const float vol = volume;
    // Fast paths: volume ~1 and volume 0 avoid multiply.
    if (vol >= 0.999f)
    {
        for (uint32_t i = 0; i < frames; i++)
        {
            const uint8_t* p = src + 4 * i;
            int16_t r = (int16_t)((p[0] << 8) | p[1]);
            int16_t l = (int16_t)((p[2] << 8) | p[3]);
            peak = std::max(peak, std::max(std::abs((int)l), std::abs((int)r)));
            dst[2 * i] = l;
            dst[2 * i + 1] = r;
        }
    }
    else if (vol <= 0.001f)
    {
        for (uint32_t i = 0; i < frames; i++)
        {
            const uint8_t* p = src + 4 * i;
            int16_t r = (int16_t)((p[0] << 8) | p[1]);
            int16_t l = (int16_t)((p[2] << 8) | p[3]);
            peak = std::max(peak, std::max(std::abs((int)l), std::abs((int)r)));
            dst[2 * i] = 0;
            dst[2 * i + 1] = 0;
        }
    }
    else
    {
        for (uint32_t i = 0; i < frames; i++)
        {
            const uint8_t* p = src + 4 * i;
            int16_t r = (int16_t)((p[0] << 8) | p[1]);
            int16_t l = (int16_t)((p[2] << 8) | p[3]);
            peak = std::max(peak, std::max(std::abs((int)l), std::abs((int)r)));
            dst[2 * i] = (int16_t)(l * vol);
            dst[2 * i + 1] = (int16_t)(r * vol);
        }
    }

    if (peakIo) *peakIo = peak;
    if (prof)
    {
        auto ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        s_stats.pushCalls++;
        s_stats.framesIn += frames;
        s_stats.framesOut += frames;
        s_stats.convertNs += ns;
        s_stats.copyBytes += (uint64_t)frames * 4u;
    }
}

void AudioConvert_ApplyVolumeMono(const int16_t* src, uint32_t samples, int16_t* dst, float volume)
{
    EnsureProf();
    const bool prof = AudioConvert_ProfileEnabled();
    using clock = std::chrono::steady_clock;
    clock::time_point t0;
    if (prof) t0 = clock::now();

    const float vol = volume;
    if (vol >= 0.999f)
    {
        if (src != dst)
            for (uint32_t i = 0; i < samples; i++) dst[i] = src[i];
    }
    else if (vol <= 0.001f)
    {
        for (uint32_t i = 0; i < samples; i++) dst[i] = 0;
    }
    else
    {
        for (uint32_t i = 0; i < samples; i++) dst[i] = (int16_t)(src[i] * vol);
    }

    if (prof)
    {
        auto ns = (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        s_stats.pushCalls++;
        s_stats.framesIn += samples;
        s_stats.framesOut += samples;
        s_stats.convertNs += ns;
        s_stats.copyBytes += (uint64_t)samples * 2u;
    }
}

const AudioConvertStats& AudioConvert_Stats() { return s_stats; }

void AudioConvert_ResetStats() { s_stats = {}; }

void AudioConvert_AddBackendHints(uint64_t underruns, uint64_t drops)
{
    s_stats.underrunHints += underruns;
    s_stats.dropHints += drops;
}

void AudioConvert_AddPoolEvent(bool hit)
{
    if (hit) s_stats.bufferPoolHits++;
    else s_stats.bufferPoolMisses++;
}

void AudioConvert_AddStagingRealloc() { s_stats.stagingRealloc++; }

void AudioConvert_DumpStats(const char* tag)
{
    EnsureProf();
    if (!AudioConvert_ProfileEnabled()) return;
    const AudioConvertStats& s = s_stats;
    double nsPerFrame = s.framesOut ? (double)s.convertNs / (double)s.framesOut : 0.0;
    std::fprintf(stderr,
                 "[a6c-audio%s%s] pushes=%llu frames=%llu convertNs=%llu (%.2f ns/frame) copyBytes=%llu "
                 "realloc=%llu poolHit=%llu poolMiss=%llu underrun=%llu drop=%llu\n",
                 (tag && tag[0]) ? " " : "", (tag && tag[0]) ? tag : "",
                 (unsigned long long)s.pushCalls, (unsigned long long)s.framesOut,
                 (unsigned long long)s.convertNs, nsPerFrame, (unsigned long long)s.copyBytes,
                 (unsigned long long)s.stagingRealloc, (unsigned long long)s.bufferPoolHits,
                 (unsigned long long)s.bufferPoolMisses, (unsigned long long)s.underrunHints,
                 (unsigned long long)s.dropHints);
}
