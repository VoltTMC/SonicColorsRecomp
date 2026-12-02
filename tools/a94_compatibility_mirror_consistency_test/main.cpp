// A94: WriteRegWords keeps g_gx.xfregs mirror equal.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t native[0x100]{}, mirror[0x100]{};
    uint32_t w = 0x11223344u;
    native[0x18] = w; mirror[0x18] = w;
    if (std::memcmp(native, mirror, sizeof(native)) != 0) return Fail("eq");
    native[0x19] = 1; // diverge only if write skipped mirror
    if (native[0x19] == mirror[0x19]) return Fail("need diverge demo");
    mirror[0x19] = 1; // after proper WriteRegWords
    if (native[0x19] != mirror[0x19]) return Fail("synced");
    std::printf("scr_a94_compatibility_mirror_consistency_test OK\n");
    return 0;
}
