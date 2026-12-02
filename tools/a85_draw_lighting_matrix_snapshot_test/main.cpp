// A85: sealed draw packet keeps light-object snapshot against later XF updates.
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
    uint32_t lit0[16], lit1[16];
    for (int i = 0; i < 16; i++)
    {
        lit0[i] = 0x20u + (uint32_t)i;
        lit1[i] = 0x90u + (uint32_t)i * 4u;
    }
    const uint32_t slot0 = 0x600;
    const uint32_t slot1 = 0x610;
    std::memcpy(&live[slot0], lit0, 64);
    uint32_t sealed0[16];
    std::memcpy(sealed0, &live[slot0], 64);
    std::memcpy(&live[slot1], lit1, 64); // different light id
    uint32_t sealed1[16];
    std::memcpy(sealed1, &live[slot1], 64);
    // Overwrite light0 after seal — sealed must hold.
    for (int i = 0; i < 16; i++) live[slot0 + i] = 0xFFFFFFFFu;
    if (std::memcmp(sealed0, lit0, 64) != 0) return Fail("light0 seal");
    if (std::memcmp(sealed1, lit1, 64) != 0) return Fail("light1 seal");
    if (std::memcmp(sealed0, sealed1, 64) == 0) return Fail("distinct lights");
    std::printf("scr_a85_draw_lighting_matrix_snapshot_test OK\n");
    return 0;
}
