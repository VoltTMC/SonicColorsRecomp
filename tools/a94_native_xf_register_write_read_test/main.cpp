// A94: native XF reg write/read + mirror.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

int main() {
    uint32_t regs[0x100]{}, mirror[0x100]{};
    auto Write = [&](uint32_t abs, uint32_t n, const uint32_t* w) -> bool {
        if (abs < 0x1000 || abs + n > 0x1100) return false;
        uint32_t b = abs - 0x1000;
        bool ch = false;
        for (uint32_t i = 0; i < n; i++) {
            if (regs[b+i] != w[i]) { regs[b+i] = w[i]; ch = true; }
            mirror[b+i] = w[i];
        }
        return ch;
    };
    auto Reg = [&](uint32_t i) { return regs[i]; };
    uint32_t proj[7];
    for (int i = 0; i < 7; i++) proj[i] = 0x3F800000u + (uint32_t)i;
    if (!Write(0x1020, 7, proj)) return Fail("write");
    if (Reg(0x20) != proj[0] || Reg(0x26) != proj[6]) return Fail("read");
    if (mirror[0x20] != proj[0]) return Fail("mirror");
    if (Write(0x0FFF, 1, proj)) return Fail("reject mem");
    if (Write(0x1100, 1, proj)) return Fail("reject hi");
    std::printf("scr_a94_native_xf_register_write_read_test OK\n");
    return 0;
}
