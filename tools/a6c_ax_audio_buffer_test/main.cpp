// A6c: AX host-buffer convert + ring ownership tests (no hardware device required).
#include "../../runtime/audio/audio_convert.h"
#include "../../runtime/audio/audio_ring.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <stdlib.h>
static void SetEnv(const char* k, const char* v) { _putenv_s(k, v); }
#else
static void SetEnv(const char* k, const char* v) { setenv(k, v, 1); }
#endif

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static void PackBeFrame(uint8_t* dst, int16_t r, int16_t l)
{
    dst[0] = (uint8_t)((uint16_t)r >> 8);
    dst[1] = (uint8_t)((uint16_t)r & 0xff);
    dst[2] = (uint8_t)((uint16_t)l >> 8);
    dst[3] = (uint8_t)((uint16_t)l & 0xff);
}

int main()
{
    SetEnv("SCR_A6C_AUDIO_PROFILE", "1");
    AudioConvert_ResetStats();

    // --- BE R,L → LE L,R volume=1
    {
        uint8_t src[8];
        PackBeFrame(src, 0x1234, (int16_t)0xABCD);
        PackBeFrame(src + 4, -1000, 2000);
        int16_t dst[4]{};
        int peak = 0;
        AudioConvert_AiBeToHostStereo(src, 2, dst, 1.0f, &peak);
        if (dst[0] != (int16_t)0xABCD || dst[1] != 0x1234) return Fail("stereo swap frame0");
        if (dst[2] != 2000 || dst[3] != -1000) return Fail("stereo swap frame1");
        if (peak < 2000) return Fail("peak");
    }

    // --- volume scale
    {
        uint8_t src[4];
        PackBeFrame(src, 10000, -10000);
        int16_t dst[2]{};
        int peak = 0;
        AudioConvert_AiBeToHostStereo(src, 1, dst, 0.5f, &peak);
        if (dst[0] != -5000 || dst[1] != 5000) return Fail("volume 0.5");
    }

    // --- mute path
    {
        uint8_t src[4];
        PackBeFrame(src, 30000, -30000);
        int16_t dst[2] = { 1, 1 };
        int peak = 0;
        AudioConvert_AiBeToHostStereo(src, 1, dst, 0.0f, &peak);
        if (dst[0] != 0 || dst[1] != 0) return Fail("mute");
        if (peak < 30000) return Fail("mute peak still tracks");
    }

    // --- mono volume
    {
        int16_t in[4] = { 100, -100, 50, 0 };
        int16_t out[4]{};
        AudioConvert_ApplyVolumeMono(in, 4, out, 0.5f);
        if (out[0] != 50 || out[1] != -50 || out[2] != 25 || out[3] != 0) return Fail("mono vol");
    }

    // --- ring wraparound + ownership
    {
        AudioSampleRing ring(8);
        int16_t a[6] = { 1, 2, 3, 4, 5, 6 };
        if (ring.Push(a, 6) != 6) return Fail("ring push6");
        if (ring.Free() != 2) return Fail("ring free");
        if (ring.Push(a, 4) != 0) return Fail("ring reject overfill");
        int16_t b[4]{};
        if (ring.Pop(b, 4) != 4) return Fail("ring pop4");
        if (b[0] != 1 || b[3] != 4) return Fail("ring pop bytes");
        int16_t c[2] = { 7, 8 };
        if (ring.Push(c, 2) != 2) return Fail("ring push wrap");
        // remaining should be 5,6,7,8
        int16_t d[8]{};
        if (ring.Pop(d, 8) != 4) return Fail("ring pop rest");
        if (d[0] != 5 || d[1] != 6 || d[2] != 7 || d[3] != 8) return Fail("ring wrap bytes");
        if (ring.Pop(d, 1) != 0) return Fail("ring empty");
    }

    // --- exhaustion
    {
        AudioSampleRing ring(4);
        int16_t x[4] = { 1, 2, 3, 4 };
        if (ring.Push(x, 4) != 4) return Fail("fill");
        if (ring.Push(x, 1) != 0) return Fail("full reject");
        int16_t y[4]{};
        if (ring.Pop(y, 4) != 4) return Fail("drain");
        if (ring.Size() != 0) return Fail("empty size");
    }

    // --- multi-voice mix order (host-side reference: sum then clamp)
    {
        int16_t v0[4] = { 1000, 1000, 2000, 2000 };
        int16_t v1[4] = { 500, -500, 1000, -1000 };
        int16_t mix[4]{};
        for (int i = 0; i < 4; i++)
        {
            int s = (int)v0[i] + (int)v1[i];
            if (s > 32767) s = 32767;
            if (s < -32768) s = -32768;
            mix[i] = (int16_t)s;
        }
        if (mix[0] != 1500 || mix[1] != 500 || mix[2] != 3000 || mix[3] != 1000) return Fail("mix order");
    }

    // --- loop boundary: convert repeating block identical → same host bytes
    {
        uint8_t blk[16];
        for (int i = 0; i < 4; i++) PackBeFrame(blk + 4 * i, (int16_t)(i * 10), (int16_t)(i * -10));
        int16_t a[8]{}, b[8]{};
        int peak = 0;
        AudioConvert_AiBeToHostStereo(blk, 4, a, 1.0f, &peak);
        AudioConvert_AiBeToHostStereo(blk, 4, b, 1.0f, &peak);
        if (std::memcmp(a, b, sizeof(a)) != 0) return Fail("deterministic convert");
    }

    // --- buffer size boundary: 0 frames / odd byte length ignored by frames=bytes/4
    {
        int16_t dst[2] = { 9, 9 };
        int peak = 0;
        AudioConvert_AiBeToHostStereo(nullptr, 0, dst, 1.0f, &peak);
        if (dst[0] != 9) return Fail("zero frames no write");
    }

    if (AudioConvert_Stats().framesOut < 8) return Fail("profile frames");
    AudioConvert_DumpStats("test");

    // --- microbench: legacy per-sample push_back vs bulk convert (same BE input)
    {
        constexpr uint32_t frames = 320;   // 10 ms @ 32 kHz
        constexpr int iters = 2000;
        std::vector<uint8_t> src(frames * 4);
        for (uint32_t i = 0; i < frames; i++)
            PackBeFrame(src.data() + 4 * i, (int16_t)(i * 3), (int16_t)(-(int)i * 2));

        auto legacy = [&]() {
            std::vector<int16_t> st;
            st.reserve(frames * 2);
            float vol = 1.0f;
            int peak = 0;
            for (uint32_t i = 0; i < frames; i++)
            {
                const uint8_t* p = src.data() + 4 * i;
                int16_t r = (int16_t)((p[0] << 8) | p[1]);
                int16_t l = (int16_t)((p[2] << 8) | p[3]);
                peak = peak > std::abs((int)l) ? peak : std::abs((int)l);
                peak = peak > std::abs((int)r) ? peak : std::abs((int)r);
                st.push_back((int16_t)(l * vol));
                st.push_back((int16_t)(r * vol));
            }
            return peak + (int)st.size();
        };
        auto bulk = [&]() {
            std::vector<int16_t> st(frames * 2);
            int peak = 0;
            AudioConvert_AiBeToHostStereo(src.data(), frames, st.data(), 1.0f, &peak);
            return peak + (int)st.size();
        };

        // warmup
        for (int i = 0; i < 50; i++)
        {
            (void)legacy();
            (void)bulk();
        }
        using clock = std::chrono::steady_clock;
        auto t0 = clock::now();
        volatile int sink = 0;
        for (int i = 0; i < iters; i++) sink += legacy();
        auto legacyNs = std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        t0 = clock::now();
        for (int i = 0; i < iters; i++) sink += bulk();
        auto bulkNs = std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        (void)sink;
        std::printf("bench frames=%u iters=%d legacy_ns=%lld bulk_ns=%lld (%.1fx)\n", frames, iters,
                    (long long)legacyNs, (long long)bulkNs,
                    bulkNs > 0 ? (double)legacyNs / (double)bulkNs : 0.0);
        if (bulkNs > legacyNs * 2) return Fail("bulk unexpectedly slower than legacy");
    }

    std::printf("scr_a6c_ax_audio_buffer_test: ok\n");
    return 0;
}
