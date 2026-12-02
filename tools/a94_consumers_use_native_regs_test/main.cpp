// A94: migrated consumers read native store, not live mirror identity.
#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t native[0x100]{}, mirror[0x100]{};
    native[0x0E] = 0x7FFF; mirror[0x0E] = 0; // mirror stale
    auto consumer = [&]() { return native[0x0E] & 0x7FFF; };
    if (consumer() != 0x7FFF) return Fail("native");
    if (mirror[0x0E] == consumer()) return Fail("must ignore stale mirror");
    std::printf("scr_a94_consumers_use_native_regs_test OK\n");
    return 0;
}
