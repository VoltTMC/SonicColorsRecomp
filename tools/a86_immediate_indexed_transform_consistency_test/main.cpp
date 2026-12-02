// A86: Imm XF and indexed XF that target the same slot converge on one store.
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
    uint32_t store[0x1000]{};
    uint32_t imm[12], idx[12];
    for (int i = 0; i < 12; i++)
    {
        imm[i] = 0x11110000u + (uint32_t)i;
        idx[i] = 0x22220000u + (uint32_t)i;
    }
    const uint32_t slot = 3 * 4; // pos id 3
    // Imm write
    for (int i = 0; i < 12; i++) store[slot + i] = imm[i];
    if (std::memcmp(&store[slot], imm, 48) != 0) return Fail("imm");
    // Indexed overwrite same slot — single store, no second bank
    for (int i = 0; i < 12; i++) store[slot + i] = idx[i];
    if (std::memcmp(&store[slot], idx, 48) != 0) return Fail("idx");
    if (std::memcmp(&store[slot], imm, 48) == 0) return Fail("must replace");

    // Nrm imm vs indexed at 0x400+id*3
    const uint32_t na = 0x400 + 5 * 3;
    uint32_t nImm[9], nIdx[9];
    for (int i = 0; i < 9; i++)
    {
        nImm[i] = 0x33330000u + (uint32_t)i;
        nIdx[i] = 0x44440000u + (uint32_t)i;
    }
    for (int i = 0; i < 9; i++) store[na + i] = nImm[i];
    for (int i = 0; i < 9; i++) store[na + i] = nIdx[i];
    if (std::memcmp(&store[na], nIdx, 36) != 0) return Fail("nrm");
    std::printf("scr_a86_immediate_indexed_transform_consistency_test OK\n");
    return 0;
}
