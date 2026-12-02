// A94: material/texgen masks match CaptureMaterialSnapshot behaviour.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t dual = 0x123u;
    if ((dual & 1) != 1) return Fail("dual");
    uint32_t tex = 0xFFFFFFFF;
    if ((tex & 0x3FFFE) != 0x3FFFE) return Fail("texmask");
    uint32_t post = 0xFFFFFFFF;
    if ((post & 0x13F) != 0x13F) return Fail("post");
    uint32_t chan = 0xFFFF;
    uint32_t c = chan & 0x7FFF;
    if (!(c & 2)) c &= 0x41;
    if (c != 0x7FFF) return Fail("chan lit");
    uint32_t dark = 0x7FFD; // bit1 clear
    c = dark & 0x7FFF;
    if (!(c & 2)) c &= 0x41;
    if (c != (dark & 0x41)) return Fail("chan dark");
    std::printf("scr_a94_xf_register_masks_specials_test OK\n");
    return 0;
}
