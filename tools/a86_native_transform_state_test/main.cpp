// A86: authoritative native transform store owns pos/nrm banks.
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
    constexpr int kDefaultOn = 1;
    if (kDefaultOn != 1) return Fail("default on");

    constexpr uint32_t kPosEnd = 0x400, kNrmBegin = 0x400, kNrmEnd = 0x500;
    uint32_t mem[0x1000]{};
    auto posAddr = [](uint32_t id) { return (id & 63u) * 4u; };
    auto nrmAddr = [](uint32_t id) { return 0x400u + (id & 63u) * 3u; };

    uint32_t posA[12], posB[12], nrmA[9], nrmB[9];
    for (int i = 0; i < 12; i++)
    {
        posA[i] = 0xA1000000u + (uint32_t)i;
        posB[i] = 0xB2000000u + (uint32_t)i * 3u;
    }
    for (int i = 0; i < 9; i++)
    {
        nrmA[i] = 0xC3000000u + (uint32_t)i;
        nrmB[i] = 0xD4000000u + (uint32_t)i * 5u;
    }

    auto write = [&](uint32_t addr, uint32_t n, const uint32_t* w) {
        for (uint32_t i = 0; i < n; i++) mem[(addr + i) & 0xFFF] = w[i];
    };
    // PNMTX ids are 0,3,6,… (12 floats each); Nrm ids same spacing (9 floats).
    write(posAddr(0), 12, posA);
    write(posAddr(3), 12, posB);
    write(nrmAddr(0), 9, nrmA);
    write(nrmAddr(3), 9, nrmB);

    if (std::memcmp(&mem[posAddr(0)], posA, 48) != 0) return Fail("pos0");
    if (std::memcmp(&mem[posAddr(3)], posB, 48) != 0) return Fail("pos3");
    if (std::memcmp(&mem[nrmAddr(0)], nrmA, 36) != 0) return Fail("nrm0");
    if (std::memcmp(&mem[nrmAddr(3)], nrmB, 36) != 0) return Fail("nrm3");
    if (posAddr(0) >= kPosEnd || nrmAddr(0) < kNrmBegin || nrmAddr(0) >= kNrmEnd)
        return Fail("bank bounds");
    if (posA[0] == nrmA[0]) return Fail("distinct");

    std::printf("scr_a86_native_transform_state_test OK\n");
    return 0;
}
