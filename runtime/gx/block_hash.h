#pragma once
// Fast non-cryptographic hashes for change detection on the GX thread (texture data,
// display lists, EFB-copy RAM). Values only live in in-memory caches: never save
// them, so either function may change.
#include <cstddef>
#include <cstdint>
#include <cstring>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

// 4 independent multiply/xorshift lanes over 32-byte blocks, then a scalar tail.
inline uint64_t ScalarHash64(const void* data, size_t n, uint64_t seed = 0x9E3779B97F4A7C15ull)
{
    const uint8_t* p = (const uint8_t*)data;
    const uint64_t M = 0x9FB21C651E98DF25ull;
    uint64_t h0 = seed ^ (n * 0xff51afd7ed558ccdull), h1 = h0 ^ 0x2545F4914F6CDD1Dull, h2 = h0 ^ 0x632BE59BD9B4E019ull, h3 = h0 ^ 0x85EBCA77C2B2AE63ull;
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
    {
        uint64_t v0, v1, v2, v3;
        memcpy(&v0, p + i, 8);
        memcpy(&v1, p + i + 8, 8);
        memcpy(&v2, p + i + 16, 8);
        memcpy(&v3, p + i + 24, 8);
        h0 = (h0 ^ v0) * M; h0 ^= h0 >> 29;
        h1 = (h1 ^ v1) * M; h1 ^= h1 >> 29;
        h2 = (h2 ^ v2) * M; h2 ^= h2 >> 29;
        h3 = (h3 ^ v3) * M; h3 ^= h3 >> 29;
    }
    uint64_t h = h0 ^ (h1 * 3) ^ (h2 * 5) ^ (h3 * 7);
    for (; i + 8 <= n; i += 8)
    {
        uint64_t v;
        memcpy(&v, p + i, 8);
        h = (h ^ v) * M;
        h ^= h >> 29;
    }
    for (; i < n; i++)
        h = (h ^ p[i]) * 0x100000001B3ull;
    h ^= h >> 32;
    h *= M;
    h ^= h >> 29;
    return h;
}

// XXH3-style SSE2 accumulation over 64-byte stripes, about twice ScalarHash64's speed
// on large buffers. The keys advance every stripe, so moving a block changes the hash.
inline uint64_t HashBlock(const void* data, size_t n, uint64_t seed = 0x9E3779B97F4A7C15ull)
{
#if defined(__SSE2__) || defined(_M_X64)
    const uint8_t* p = (const uint8_t*)data;
    if (n < 64) return ScalarHash64(p, n, seed);
    const __m128i step = _mm_set_epi64x(0x165667B19E3779F9ll, (long long)0x9E3779B185EBCA87ull);
    __m128i k0 = _mm_set_epi64x(0x1CAD21F72C81017Cll, (long long)0xBE4BA423396CFEB8ull);
    __m128i k1 = _mm_set_epi64x((long long)0xDB979083E96DD4DEull, 0x1F67B3B7A4A44072ll);
    __m128i k2 = _mm_set_epi64x(0x78E5C0CC4EE679CBll, 0x2172FFCC7DD05A82ll);
    __m128i k3 = _mm_set_epi64x((long long)0x8E2443F7744608B8ull, 0x4C263A81E69035E0ll);
    __m128i a0 = _mm_set1_epi64x((long long)(seed ^ n)), a1 = _mm_set1_epi64x((long long)(seed * 3));
    __m128i a2 = _mm_set1_epi64x((long long)~seed), a3 = _mm_set1_epi64x((long long)(seed + n));
    size_t i = 0;
    auto acc = [&](__m128i& a, __m128i k, size_t off) {
        const __m128i d = _mm_loadu_si128((const __m128i*)(p + i + off));
        const __m128i x = _mm_xor_si128(d, k);
        const __m128i prod = _mm_mul_epu32(x, _mm_shuffle_epi32(x, 0x31));
        a = _mm_add_epi64(a, _mm_add_epi64(prod, _mm_shuffle_epi32(d, 0x4E)));
    };
    for (; i + 64 <= n; i += 64)
    {
        acc(a0, k0, 0);
        acc(a1, k1, 16);
        acc(a2, k2, 32);
        acc(a3, k3, 48);
        k0 = _mm_add_epi64(k0, step);
        k1 = _mm_add_epi64(k1, step);
        k2 = _mm_add_epi64(k2, step);
        k3 = _mm_add_epi64(k3, step);
    }
    uint64_t lanes[8];
    _mm_storeu_si128((__m128i*)lanes, a0);
    _mm_storeu_si128((__m128i*)(lanes + 2), a1);
    _mm_storeu_si128((__m128i*)(lanes + 4), a2);
    _mm_storeu_si128((__m128i*)(lanes + 6), a3);
    const uint64_t M = 0x9FB21C651E98DF25ull;
    uint64_t h = seed ^ n;
    for (int l = 0; l < 8; l++)
    {
        h = (h ^ lanes[l]) * M;
        h ^= h >> 29;
    }
    return ScalarHash64(p + i, n - i, h);   // tail under 64 bytes
#else
    return ScalarHash64(data, n, seed);
#endif
}
