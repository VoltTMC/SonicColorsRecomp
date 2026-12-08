#include <cstdint>
#include <cstdio>
#include <cstring>

// Link-free smoke: burst packet size math + consecutive 0x61 layout.
static uint32_t Be32(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static size_t MeasureBurst(const uint8_t* p, size_t left)
{
    size_t run = 0;
    while (run + 5 <= left && p[run] == 0x61)
        run += 5;
    return run;
}

int main()
{
    uint8_t buf[20];
    std::memset(buf, 0, sizeof(buf));
    buf[0] = 0x61;
    buf[1] = 0x40;
    buf[2] = 0x00;
    buf[3] = 0x00;
    buf[4] = 0x17; // ZMODE-ish
    buf[5] = 0x61;
    buf[6] = 0x41;
    buf[7] = 0x00;
    buf[8] = 0x00;
    buf[9] = 0x41; // CMODE0-ish
    buf[10] = 0x10; // not BP — stop
    if (MeasureBurst(buf, sizeof(buf)) != 10)
    {
        std::printf("scr_a173_bp_burst_apply_test FAIL measure\n");
        return 1;
    }
    if (Be32(buf + 1) != 0x40000017u || Be32(buf + 6) != 0x41000041u)
    {
        std::printf("scr_a173_bp_burst_apply_test FAIL be32\n");
        return 1;
    }
    std::printf("scr_a173_bp_burst_apply_test OK\n");
    return 0;
}
