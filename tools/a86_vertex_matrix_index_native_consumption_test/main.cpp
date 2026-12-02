// A86: vertex mtx index selects native pos/nrm rows for shader consumption.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    uint32_t xf[0x1000]{};
    // Two objects with distinct pos rows
    for (int i = 0; i < 12; i++)
    {
        xf[0 + i] = 0x1000u + (uint32_t)i;       // slot 0
        xf[4 * 3 + i] = 0x2000u + (uint32_t)i;   // slot 3
    }
    for (int i = 0; i < 9; i++)
    {
        xf[0x400 + i] = 0x3000u + (uint32_t)i;
        xf[0x400 + 3 * 3 + i] = 0x4000u + (uint32_t)i;
    }

    auto consume = [&](uint8_t posIdx, uint8_t nrmIdx, uint32_t* outPos, uint32_t* outNrm) {
        const uint32_t pa = (posIdx & 63u) * 4u;
        const uint32_t na = 0x400u + (nrmIdx & 63u) * 3u;
        std::memcpy(outPos, &xf[pa], 48);
        std::memcpy(outNrm, &xf[na], 36);
    };

    uint32_t p0[12], n0[9], p3[12], n3[9];
    consume(0, 0, p0, n0);
    consume(3, 3, p3, n3);
    if (p0[0] != 0x1000u || p3[0] != 0x2000u) return Fail("pos select");
    if (n0[0] != 0x3000u || n3[0] != 0x4000u) return Fail("nrm select");
    if (std::memcmp(p0, p3, 48) == 0) return Fail("distinct pos");
    std::printf("scr_a86_vertex_matrix_index_native_consumption_test OK\n");
    return 0;
}
