#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Hot path: write valid without requiring a mutex when GX-thread exclusive.
static void HotMarkValid(uint8_t* valid, uint64_t* reestablish, uint32_t reg, bool wasValid)
{
    if (!wasValid) (*reestablish)++;
    valid[reg] = 1;
}

int main()
{
    uint8_t valid[0x100]{};
    uint64_t re = 0;
    HotMarkValid(valid, &re, 0x41, false);
    if (!valid[0x41] || re != 1) return Fail("first");
    HotMarkValid(valid, &re, 0x41, true);
    if (re != 1) return Fail("repeat");
    std::printf("scr_a172_bp_shadow_unlock_test OK\n");
    return 0;
}
