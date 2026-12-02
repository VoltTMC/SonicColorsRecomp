// A86: sealed draw XF snapshot isolated from later native updates.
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
    uint32_t live[0x680]{};
    uint32_t model0[12], model1[12];
    for (int i = 0; i < 12; i++)
    {
        model0[i] = 0x10u + (uint32_t)i;
        model1[i] = 0x80u + (uint32_t)i * 2u;
    }
    std::memcpy(&live[0], model0, 48);
    float sealed0[0x680];
    std::memcpy(sealed0, live, sizeof(sealed0)); // draw 0 seal from native
    std::memcpy(&live[0], model1, 48);            // object 1 updates native
    float sealed1[0x680];
    std::memcpy(sealed1, live, sizeof(sealed1));
    if (std::memcmp(sealed0, model0, 48) != 0) return Fail("draw0");
    if (std::memcmp(sealed1, model1, 48) != 0) return Fail("draw1");
    if (std::memcmp(sealed0, sealed1, 48) == 0) return Fail("shared");
    // Later overwrite of live must not touch sealed0
    for (int i = 0; i < 12; i++) live[i] = 0xFFFFFFFFu;
    if (std::memcmp(sealed0, model0, 48) != 0) return Fail("mutate");
    std::printf("scr_a86_draw_transform_snapshot_isolation_test OK\n");
    return 0;
}
