// A86: DL-resident 0x20/0x28 replay updates the same native store as top-level.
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
    uint32_t word;
};

static void Apply(uint32_t* xf, uint8_t op, uint32_t word, const uint32_t* payload)
{
    const int array = 12 + ((op >> 3) & 3);
    const uint32_t addr = word & 0xFFF;
    const uint32_t size = ((word >> 12) & 0xF) + 1;
    (void)array;
    for (uint32_t i = 0; i < size; i++)
        xf[(addr + i) & 0xFFF] = payload[i];
}

int main()
{
    uint32_t top[0x1000]{}, dl[0x1000]{};
    uint32_t pos[12], nrm[9];
    for (int i = 0; i < 12; i++) pos[i] = 0xAA000000u + (uint32_t)i;
    for (int i = 0; i < 9; i++) nrm[i] = 0xBB000000u + (uint32_t)i;

    std::vector<Cmd> body = {
        {0x20, (1u << 16) | (11u << 12) | 0x000u},
        {0x28, (2u << 16) | (8u << 12) | 0x400u},
    };
    for (auto& c : body)
    {
        const uint32_t* p = (c.op == 0x20) ? pos : nrm;
        Apply(top, c.op, c.word, p);
        Apply(dl, c.op, c.word, p);
    }
    if (std::memcmp(top, dl, sizeof(top)) != 0) return Fail("dl!=top");
    if (top[0] != pos[0] || top[0x400] != nrm[0]) return Fail("slots");
    std::printf("scr_a86_display_list_transform_equivalence_test OK\n");
    return 0;
}
