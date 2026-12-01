#pragma once
// Bounded SPSC ring of fixed-capacity audio sample slots (int16 frames*channels).
// Used by A6c tests and as the ownership model documentation for host submit buffers.
// Not lock-free across multiple producers — single producer / single consumer only.
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

class AudioSampleRing
{
public:
    explicit AudioSampleRing(size_t capacitySamples = 0) { Reset(capacitySamples); }

    void Reset(size_t capacitySamples)
    {
        m_cap = capacitySamples;
        m_data.assign(capacitySamples, 0);
        m_r.store(0, std::memory_order_relaxed);
        m_w.store(0, std::memory_order_relaxed);
    }

    size_t Capacity() const { return m_cap; }

    size_t Size() const
    {
        size_t w = m_w.load(std::memory_order_acquire);
        size_t r = m_r.load(std::memory_order_relaxed);
        return w >= r ? w - r : 0;
    }

    size_t Free() const { return m_cap - Size(); }

    // Push up to n samples; returns samples written (0 if full / would need partial — we require full fit).
    size_t Push(const int16_t* src, size_t n)
    {
        if (!n || !src) return 0;
        if (Free() < n) return 0;
        size_t w = m_w.load(std::memory_order_relaxed);
        size_t r = m_r.load(std::memory_order_acquire);
        (void)r;
        size_t idx = w % m_cap;
        size_t first = std::min(n, m_cap - idx);
        std::memcpy(m_data.data() + idx, src, first * sizeof(int16_t));
        if (first < n)
            std::memcpy(m_data.data(), src + first, (n - first) * sizeof(int16_t));
        m_w.store(w + n, std::memory_order_release);
        return n;
    }

    // Pop up to n samples into dst; returns samples read (may be short).
    size_t Pop(int16_t* dst, size_t n)
    {
        if (!n || !dst) return 0;
        size_t avail = Size();
        if (!avail) return 0;
        n = std::min(n, avail);
        size_t r = m_r.load(std::memory_order_relaxed);
        size_t idx = r % m_cap;
        size_t first = std::min(n, m_cap - idx);
        std::memcpy(dst, m_data.data() + idx, first * sizeof(int16_t));
        if (first < n)
            std::memcpy(dst + first, m_data.data(), (n - first) * sizeof(int16_t));
        m_r.store(r + n, std::memory_order_release);
        return n;
    }

private:
    size_t m_cap = 0;
    std::vector<int16_t> m_data;
    std::atomic<size_t> m_r{ 0 };
    std::atomic<size_t> m_w{ 0 };
};
