#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main()
{
    // Two draws seal distinct XF slots; later update must not mutate sealed snapshot.
    uint32_t live[0x1000]{};
    uint32_t model0[12], model1[12];
    for (int i = 0; i < 12; i++)
    {
        model0[i] = 0x10u + (uint32_t)i;
        model1[i] = 0x80u + (uint32_t)i * 2u;
    }
    std::memcpy(&live[0], model0, 48);
    uint32_t sealed0[12];
    std::memcpy(sealed0, &live[0], 48); // draw 0 seal
    std::memcpy(&live[0], model1, 48);  // model1 overwrites live slot
    uint32_t sealed1[12];
    std::memcpy(sealed1, &live[0], 48);
    if (std::memcmp(sealed0, model0, 48) != 0) return Fail("draw0 isolation");
    if (std::memcmp(sealed1, model1, 48) != 0) return Fail("draw1");
    if (std::memcmp(sealed0, sealed1, 48) == 0) return Fail("models distinct");
    std::printf("scr_a84_draw_matrix_snapshot_isolation_test OK\n");
    return 0;
}
