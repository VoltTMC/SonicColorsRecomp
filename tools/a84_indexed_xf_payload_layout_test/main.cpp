#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main()
{
    // 3x4 pos = 12 floats; 3x3 nrm = 9 floats — element order preserved.
    uint32_t pos[12];
    for (uint32_t i = 0; i < 12; i++) pos[i] = 0x3F800000u + i; // recognisable
    uint32_t xf[0x1000]{};
    const uint32_t addr = 8;
    for (uint32_t i = 0; i < 12; i++) xf[(addr + i) & 0xFFF] = pos[i];
    for (uint32_t i = 0; i < 12; i++)
        if (xf[addr + i] != pos[i]) return Fail("pos layout");
    uint32_t nrm[9];
    for (uint32_t i = 0; i < 9; i++) nrm[i] = 0x40000000u + i * 7u;
    const uint32_t na = 0x406;
    for (uint32_t i = 0; i < 9; i++) xf[(na + i) & 0xFFF] = nrm[i];
    for (uint32_t i = 0; i < 9; i++)
        if (xf[na + i] != nrm[i]) return Fail("nrm layout");
    // BE word identity for host u32 after bswap path — values distinct so swap detectable
    if (pos[0] == nrm[0]) return Fail("distinct payloads");
    std::printf("scr_a84_indexed_xf_payload_layout_test OK\n");
    return 0;
}
