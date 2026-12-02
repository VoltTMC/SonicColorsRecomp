// A86: indexed Pos/Nrm FIFO unpack ≡ typed cmd → same native mem words.
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Cmd
{
    int array;
    uint32_t index, size, addr;
};

static uint32_t Rotl(uint32_t v, uint32_t n) { return (v << n) | (v >> (32 - n)); }

static Cmd DirectPos(uint16_t index, uint32_t id)
{
    return {12, index, 12, (id * 4u) & 0xFFF};
}
static Cmd DirectNrm(uint16_t index, uint32_t id)
{
    return {13, index, 9, (0x400u + id * 3u) & 0xFFF};
}
static Cmd Unpack(uint8_t op, uint32_t word)
{
    return {12 + ((op >> 3) & 3), word >> 16, ((word >> 12) & 0xF) + 1, word & 0xFFF};
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    uint32_t native[0x1000]{}, fifo[0x1000]{};
    for (uint32_t id = 0; id < 8; id++)
    {
        uint32_t payload[12];
        for (uint32_t i = 0; i < 12; i++) payload[i] = 0xE0000000u + id * 16u + i;

        Cmd d = DirectPos(1, id);
        uint32_t word = ((uint32_t)1 << 16) | (0xBu << 12) | ((Rotl(id, 2) & 0xFFFFFFFC) & 0xFFF);
        Cmd f = Unpack(0x20, word);
        if (d.array != f.array || d.index != f.index || d.size != f.size || d.addr != f.addr)
            return Fail("pos cmd");
        for (uint32_t i = 0; i < 12; i++)
        {
            native[(d.addr + i) & 0xFFF] = payload[i];
            fifo[(f.addr + i) & 0xFFF] = payload[i];
        }

        uint32_t np[9];
        for (uint32_t i = 0; i < 9; i++) np[i] = 0xF0000000u + id * 9u + i;
        d = DirectNrm(2, id);
        uint32_t t = (Rotl(id, 2) & 0xFFFFFFFC) - id + 0x400;
        word = ((uint32_t)2 << 16) | (0x8u << 12) | (t & 0xFFF);
        f = Unpack(0x28, word);
        if (d.array != f.array || d.index != f.index || d.size != f.size || d.addr != f.addr)
            return Fail("nrm cmd");
        for (uint32_t i = 0; i < 9; i++)
        {
            native[(d.addr + i) & 0xFFF] = np[i];
            fifo[(f.addr + i) & 0xFFF] = np[i];
        }
    }
    if (std::memcmp(native, fifo, sizeof(native)) != 0) return Fail("state diverge");
    std::printf("scr_a86_indexed_xf_native_state_equivalence_test OK\n");
    return 0;
}
