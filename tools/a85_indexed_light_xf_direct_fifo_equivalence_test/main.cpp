// A85: LightObjIndx typed cmd ≡ FIFO 0x38 unpack (libogc GX_LoadLightObjIdx).
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Cmd
{
    uint8_t op;
    int array;
    uint32_t index, size, xfAddr;
};

static Cmd MakeLight(uint16_t index, uint8_t litId)
{
    Cmd c{};
    c.op = 0x38;
    c.array = 15;
    c.index = index;
    c.size = 16;
    c.xfAddr = (0x600u | ((uint32_t)(litId & 7u) << 4)) & 0xFFF;
    return c;
}

static void PackFifo(uint16_t index, uint8_t litId, uint8_t& op, uint32_t& word)
{
    op = 0x38;
    word = ((uint32_t)index << 16) | 0xF000u | (0x600u | ((uint32_t)(litId & 7u) << 4));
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
    uint32_t xfD[0x1000]{}, xfF[0x1000]{};
    for (uint8_t lit = 0; lit < 8; lit++)
    {
        for (uint16_t idx = 0; idx < 4; idx++)
        {
            Cmd d = MakeLight(idx, lit);
            uint8_t op = 0;
            uint32_t word = 0;
            PackFifo(idx, lit, op, word);
            Cmd f = Unpack(op, word);
            if (d.op != f.op || d.array != f.array || d.index != f.index || d.size != f.size ||
                d.xfAddr != f.xfAddr)
                return Fail("light field mismatch");
            uint32_t payload[16];
            for (uint32_t i = 0; i < 16; i++)
                payload[i] = 0xB1000000u + (uint32_t)lit * 31u + i * 5u + idx;
            for (uint32_t i = 0; i < 16; i++)
            {
                xfD[(d.xfAddr + i) & 0xFFF] = payload[i];
                xfF[(f.xfAddr + i) & 0xFFF] = payload[i];
            }
        }
    }
    if (std::memcmp(xfD, xfF, sizeof(xfD)) != 0) return Fail("xf diverge");
    if (MakeLight(0, 0).xfAddr == MakeLight(0, 1).xfAddr) return Fail("lit slots");
    std::printf("scr_a85_indexed_light_xf_direct_fifo_equivalence_test OK\n");
    return 0;
}
