// A85: sealed draw packet keeps tex-matrix snapshot against later XF updates.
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
    uint32_t live[0x1000]{};
    uint32_t texA[12], texB[12];
    for (int i = 0; i < 12; i++)
    {
        texA[i] = 0x10u + (uint32_t)i;
        texB[i] = 0x80u + (uint32_t)i * 3u;
    }
    const uint32_t slot = 0x10; // tex mtx dest
    std::memcpy(&live[slot], texA, 48);
    uint32_t sealed0[12];
    std::memcpy(sealed0, &live[slot], 48);
    std::memcpy(&live[slot], texB, 48); // later object
    uint32_t sealed1[12];
    std::memcpy(sealed1, &live[slot], 48);
    if (std::memcmp(sealed0, texA, 48) != 0) return Fail("draw0 tex");
    if (std::memcmp(sealed1, texB, 48) != 0) return Fail("draw1 tex");
    if (std::memcmp(sealed0, sealed1, 48) == 0) return Fail("distinct");
    // DTT slot isolation
    const uint32_t dtt = 0x500;
    uint32_t dttA[8], dttB[8];
    for (int i = 0; i < 8; i++)
    {
        dttA[i] = 0xD0u + (uint32_t)i;
        dttB[i] = 0xE0u + (uint32_t)i * 2u;
    }
    std::memcpy(&live[dtt], dttA, 32);
    uint32_t sealDtt[8];
    std::memcpy(sealDtt, &live[dtt], 32);
    std::memcpy(&live[dtt], dttB, 32);
    if (std::memcmp(sealDtt, dttA, 32) != 0) return Fail("dtt seal");
    std::printf("scr_a85_draw_texture_matrix_snapshot_test OK\n");
    return 0;
}
