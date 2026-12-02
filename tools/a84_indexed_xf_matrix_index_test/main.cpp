#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
static uint32_t Rotl(uint32_t v, uint32_t n) { return (v << n) | (v >> (32 - n)); }
int main()
{
    for (uint32_t id = 0; id < 64; id++)
    {
        uint32_t posAddr = (id * 4u) & 0xFFF;
        uint32_t packAddr = (Rotl(id, 2) & 0xFFFFFFFC) & 0xFFF;
        if (posAddr != packAddr) return Fail("pos id scale");
        uint32_t nrmAddr = (0x400u + id * 3u) & 0xFFF;
        uint32_t t = (Rotl(id, 2) & 0xFFFFFFFC) - id + 0x400;
        if ((t & 0xFFF) != nrmAddr) return Fail("nrm id scale");
    }
    // Boundary indices
    if (((uint32_t)0xFFFF << 16) >> 16 != 0xFFFFu) return Fail("index width");
    std::printf("scr_a84_indexed_xf_matrix_index_test OK\n");
    return 0;
}
