// A81: pipeline fingerprints must include depth/blend/colour-write/shader identity.
#include <cstdint>
#include <cstdio>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

struct PipeFp
{
    uint64_t vs = 0, fs = 0;
    uint8_t depthTest = 0, depthWrite = 0, cmp = 0;
    uint8_t blendEnable = 0, srcRGB = 0, dstRGB = 0;
    uint8_t colorWriteMask = 0xF;
    uint8_t cull = 0;

    uint64_t Hash() const
    {
        uint64_t h = vs ^ (fs * 0x9e3779b97f4a7c15ull);
        h ^= (uint64_t)depthTest << 1;
        h ^= (uint64_t)depthWrite << 2;
        h ^= (uint64_t)cmp << 8;
        h ^= (uint64_t)blendEnable << 16;
        h ^= (uint64_t)srcRGB << 17;
        h ^= (uint64_t)dstRGB << 25;
        h ^= (uint64_t)colorWriteMask << 32;
        h ^= (uint64_t)cull << 40;
        return h;
    }
};

int main()
{
    PipeFp base{};
    base.vs = 1;
    base.fs = 2;
    base.depthTest = 1;
    base.depthWrite = 1;
    base.cmp = 7;
    base.colorWriteMask = 0xF;

    PipeFp a = base;
    Expect(a.Hash() == base.Hash(), "identical fingerprint");

    a.depthWrite = 0;
    Expect(a.Hash() != base.Hash(), "depth write in fingerprint");

    a = base;
    a.blendEnable = 1;
    a.srcRGB = 4;
    a.dstRGB = 5;
    Expect(a.Hash() != base.Hash(), "blend in fingerprint");

    a = base;
    a.colorWriteMask = 0x0;
    Expect(a.Hash() != base.Hash(), "colour-write mask in fingerprint");

    a = base;
    a.fs = 3;
    Expect(a.Hash() != base.Hash(), "shader module in fingerprint");

    a = base;
    a.cull = 1;
    Expect(a.Hash() != base.Hash(), "cull mode in fingerprint");

    // Compatible reuse: identical state may share pipeline.
    PipeFp b = base;
    Expect(b.Hash() == base.Hash(), "compatible draws share pipe");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a81_pipeline_fingerprint_completeness_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a81_pipeline_fingerprint_completeness_test: ok\n");
    return 0;
}
