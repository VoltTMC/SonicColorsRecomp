// A131: libc memcpy vs A5o staged geom copy — byte-identical results.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static void StagedCopy(void* dst, const void* src, size_t n)
{
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
    {
        uint64_t a, b, c, e;
        std::memcpy(&a, s + i, 8);
        std::memcpy(&b, s + i + 8, 8);
        std::memcpy(&c, s + i + 16, 8);
        std::memcpy(&e, s + i + 24, 8);
        std::memcpy(d + i, &a, 8);
        std::memcpy(d + i + 8, &b, 8);
        std::memcpy(d + i + 16, &c, 8);
        std::memcpy(d + i + 24, &e, 8);
    }
    if (i < n) std::memcpy(d + i, s + i, n - i);
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    const size_t sizes[] = {0, 1, 15, 64, 255, 256, 257, 1024, 4097, 340320};
    for (size_t n : sizes)
    {
        std::vector<uint8_t> src(n ? n : 1);
        for (size_t i = 0; i < n; i++) src[i] = (uint8_t)(i * 17u + 3u);
        std::vector<uint8_t> a(n), b(n);
        if (n)
        {
            std::memcpy(a.data(), src.data(), n);
            StagedCopy(b.data(), src.data(), n);
            if (std::memcmp(a.data(), b.data(), n) != 0) return Fail("mismatch");
        }
    }
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("=0");
    if (ParseOnUnlessZero("1") != 1) return Fail("=1");
    std::printf("scr_a131_geom_memcpy_test OK\n");
    return 0;
}
