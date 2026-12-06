// A132: base VB/IB bind + DrawIndexed offset model.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

struct DrawEncode
{
    uint32_t firstIndex = 0;
    int32_t baseVertex = 0;
    bool usedBase = false;
    bool skippedVb = false;
    bool skippedIb = false;
};

struct Binder
{
    bool bound = false;
    uint64_t vb = 0, ib = 0;
    uint32_t ibType = 4;
    uint64_t vbBind = 0, ibBind = 0, vbSkip = 0, ibSkip = 0, fallback = 0;

    DrawEncode Encode(bool opt, uint64_t vbBuf, uint64_t ibBuf, uint32_t idxStride, uint32_t stride,
                      uint64_t vbOff, uint64_t ibOff, uint32_t firstIndex, int32_t baseVertex)
    {
        DrawEncode out{};
        if (opt && stride > 0 && (vbOff % stride) == 0 && (ibOff % idxStride) == 0 &&
            (vbOff / stride) <= (uint64_t)INT32_MAX)
        {
            if (!bound || vb != vbBuf)
            {
                vb = vbBuf;
                vbBind++;
            }
            else
            {
                vbSkip++;
                out.skippedVb = true;
            }
            if (!bound || ib != ibBuf || ibType != idxStride)
            {
                ib = ibBuf;
                ibType = idxStride;
                ibBind++;
            }
            else
            {
                ibSkip++;
                out.skippedIb = true;
            }
            bound = true;
            out.firstIndex = (uint32_t)(ibOff / idxStride) + firstIndex;
            out.baseVertex = (int32_t)(vbOff / stride) + baseVertex;
            out.usedBase = true;
            return out;
        }
        fallback++;
        bound = false;
        vb = ib = 0;
        out.firstIndex = firstIndex;
        out.baseVertex = baseVertex;
        return out;
    }
};

int main()
{
    Binder b;
    auto d0 = b.Encode(true, 1, 2, 4, 32, 0, 0, 0, 0);
    if (!d0.usedBase || d0.firstIndex != 0 || d0.baseVertex != 0) return Fail("first");
    if (b.vbBind != 1 || b.ibBind != 1) return Fail("first binds");

    auto d1 = b.Encode(true, 1, 2, 4, 32, 320, 40, 0, 0);
    if (!d1.usedBase || !d1.skippedVb || !d1.skippedIb) return Fail("sticky");
    if (d1.firstIndex != 10 || d1.baseVertex != 10) return Fail("offsets");

    auto d2 = b.Encode(true, 1, 2, 4, 32, 16, 0, 0, 0); // misaligned vb
    if (d2.usedBase || b.fallback != 1) return Fail("fallback align");

    auto d3 = b.Encode(true, 1, 2, 4, 32, 64, 8, 3, 1);
    if (!d3.usedBase) return Fail("rebind after fallback");
    if (d3.firstIndex != 5 || d3.baseVertex != 3) return Fail("compose");

    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default");
    if (ParseOnUnlessZero("0") != 0) return Fail("=0");
    std::printf("scr_a132_geom_base_bind_test OK\n");
    return 0;
}
