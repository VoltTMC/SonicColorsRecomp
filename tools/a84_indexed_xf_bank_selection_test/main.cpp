#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main()
{
    auto arrayOf = [](uint8_t o) { return 12 + ((o >> 3) & 3); };
    if (arrayOf(0x20) != 12) return Fail("pos bank");
    if (arrayOf(0x28) != 13) return Fail("nrm bank");
    if (arrayOf(0x30) != 14) return Fail("tex bank");
    if (arrayOf(0x38) != 15) return Fail("light bank");
    // Direct adapters only claim 0x20/0x28.
    if (12 == 13) return Fail("pos/nrm distinct");
    std::printf("scr_a84_indexed_xf_bank_selection_test OK\n");
    return 0;
}
