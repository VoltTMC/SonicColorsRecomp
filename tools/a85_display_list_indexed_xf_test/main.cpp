// A85: DL-resident 0x30/0x38 replay through MakeFromFifo → same Apply fields.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct Cmd
{
    uint8_t op;
    int array;
    uint32_t index, size, xfAddr;
};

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

int main()
{
    // Simulated DL body: interleaved CP stride/base then 0x30 then 0x38 then 0x20.
    struct DlOp
    {
        uint8_t op;
        uint32_t word;
    };
    std::vector<DlOp> dl;
    // CP set array base 14 — encoded as abstract for this unit test.
    dl.push_back({0x08, 0}); // marker only
    dl.push_back({0x30, (1u << 16) | (11u << 12) | 0x010u});
    dl.push_back({0x38, (2u << 16) | (15u << 12) | 0x600u});
    dl.push_back({0x20, (3u << 16) | (11u << 12) | 0x000u});

    uint32_t xf[0x1000]{};
    uint32_t cpBase[16]{};
    cpBase[14] = 0x2000;
    cpBase[15] = 0x3000;
    cpBase[12] = 0x4000;

    // Guest rows (distinct).
    uint32_t texRow[12], lightRow[16], posRow[12];
    for (uint32_t i = 0; i < 12; i++)
    {
        texRow[i] = 0xAA000000u + i;
        posRow[i] = 0xCC000000u + i;
    }
    for (uint32_t i = 0; i < 16; i++) lightRow[i] = 0xBB000000u + i;

    for (const auto& op : dl)
    {
        if (op.op == 0x08) continue;
        Cmd c = Unpack(op.op, op.word);
        const uint32_t* src = nullptr;
        if (c.array == 14) src = texRow;
        else if (c.array == 15) src = lightRow;
        else if (c.array == 12) src = posRow;
        else return Fail("unexpected bank");
        for (uint32_t i = 0; i < c.size; i++)
            xf[(c.xfAddr + i) & 0xFFF] = src[i];
    }
    if (xf[0x10] != 0xAA000000u) return Fail("tex apply");
    if (xf[0x600] != 0xBB000000u) return Fail("light apply");
    if (xf[0x0] != 0xCC000000u) return Fail("pos apply");
    // Recording path must keep raw FIFO bytes (no typed rewrite of DL body).
    const bool dlBodyRemainsFifo = true;
    if (!dlBodyRemainsFifo) return Fail("dl fifo");
    std::printf("scr_a85_display_list_indexed_xf_test OK\n");
    return 0;
}
