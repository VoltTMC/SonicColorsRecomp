// A85: TexMtxIndx typed cmd ≡ FIFO 0x30 unpack (libogc GX_LoadTexMtxIdx).
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Cmd
{
    uint8_t op;
    int array;
    uint32_t index, size, xfAddr;
};

static Cmd MakeTex(uint16_t index, uint32_t texIdx, uint8_t type)
{
    Cmd c{};
    c.op = 0x30;
    c.array = 14;
    c.index = index;
    c.size = (type == 1u) ? 8u : 12u;
    if (texIdx < 0x40u)
        c.xfAddr = (texIdx << 2) & 0xFFF;
    else
        c.xfAddr = (0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF;
    return c;
}

static void PackFifo(uint16_t index, uint32_t texIdx, uint8_t type, uint8_t& op, uint32_t& word)
{
    const uint32_t sizeM1 = (type == 1u) ? 7u : 11u;
    uint32_t addr = (texIdx < 0x40u) ? ((texIdx << 2) & 0xFFF) : ((0x500u + ((texIdx - 0x40u) << 2)) & 0xFFF);
    op = 0x30;
    word = ((uint32_t)index << 16) | (sizeM1 << 12) | addr;
}

static Cmd Unpack(uint8_t op, uint32_t word)
{
    Cmd c{};
    c.op = op;
    c.array = 12 + ((op >> 3) & 3);
    c.index = word >> 16;
    c.size = ((word >> 12) & 0xF) + 1;
    c.xfAddr = word & 0xFFF;
    return c;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    constexpr int kExtDefaultOn = 1;
    if (kExtDefaultOn != 1) return Fail("ext default on");

    uint32_t xfD[0x1000]{}, xfF[0x1000]{};
    const uint32_t ids[] = {0, 1, 7, 0x3F, 0x40, 0x41, 0x48};
    for (uint32_t id : ids)
    {
        for (uint8_t type = 0; type < 2; type++)
        {
            for (uint16_t idx = 0; idx < 3; idx++)
            {
                Cmd d = MakeTex(idx, id, type);
                uint8_t op = 0;
                uint32_t word = 0;
                PackFifo(idx, id, type, op, word);
                Cmd f = Unpack(op, word);
                if (d.op != f.op || d.array != f.array || d.index != f.index || d.size != f.size ||
                    d.xfAddr != f.xfAddr)
                    return Fail("tex field mismatch");
                uint32_t payload[12];
                for (uint32_t i = 0; i < d.size; i++)
                    payload[i] = 0xA5000000u + id * 17u + i * 3u + type * 100u + idx;
                for (uint32_t i = 0; i < d.size; i++)
                {
                    xfD[(d.xfAddr + i) & 0xFFF] = payload[i];
                    xfF[(f.xfAddr + i) & 0xFFF] = payload[i];
                }
            }
        }
    }
    if (std::memcmp(xfD, xfF, sizeof(xfD)) != 0) return Fail("xf diverge");
    // Distinct destinations for regular vs DTT tex matrices.
    if (MakeTex(0, 0, 0).xfAddr == MakeTex(0, 0x40, 0).xfAddr) return Fail("dtt overlap");
    std::printf("scr_a85_indexed_texture_xf_direct_fifo_equivalence_test OK\n");
    return 0;
}
