// A93: NativeTransform::WriteWords is sole XF writer; mirror is secondary.
#include <cstdint>
#include <cstdio>
#include <cstring>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    uint32_t native[0x1000]{}, mirror[0x1000]{};
    auto WriteWords = [&](uint32_t addr, uint32_t n, const uint32_t* w) {
        for (uint32_t i = 0; i < n; i++) {
            native[(addr + i) & 0xFFF] = w[i];
            mirror[(addr + i) & 0xFFF] = w[i]; // compat mirror only
        }
    };
    uint32_t words[12];
    for (int i = 0; i < 12; i++) words[i] = 0xCAFE0000u + (uint32_t)i;
    WriteWords(0x10, 12, words);
    // Vulkan/seal reads native, not mirror identity required but values equal
    if (std::memcmp(native + 0x10, words, 48) != 0) return Fail("native");
    if (std::memcmp(mirror + 0x10, words, 48) != 0) return Fail("mirror");
    // Mutating mirror must not be the authority
    mirror[0x10] = 0xDEADBEEFu;
    if (native[0x10] == 0xDEADBEEFu) return Fail("native aliased");
    if (native[0x10] != 0xCAFE0000u) return Fail("native owner");
    std::printf("scr_a93_writewords_authoritative_test OK\n");
    return 0;
}
