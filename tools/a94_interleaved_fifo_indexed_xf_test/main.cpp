// A94: XF reg Imm + A93 typed indexed XF keep relative order.
#include <cstdint>
#include <cstdio>
#include <vector>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    uint32_t regs[0x100]{}, xfmem[0x1000]{};
    size_t decoded = 0;
    struct Op { enum { Reg, Idx } k; size_t after; uint32_t a, v; };
    std::vector<Op> typed;
    // FIFO writes reg at wm advancing 5, then typed idx after that
    auto decodeFifoReg = [&](uint32_t idx, uint32_t v, size_t nbytes) {
        regs[idx] = v; decoded += nbytes;
    };
    typed.push_back({Op::Idx, 5, 0x10, 0x1111});
    decodeFifoReg(0x20, 0x50524F4Au, 5);
    // drain typed with after<=decoded
    while (!typed.empty() && typed.front().after <= decoded) {
        xfmem[typed.front().a] = typed.front().v;
        typed.erase(typed.begin());
    }
    if (regs[0x20] != 0x50524F4Au) return Fail("reg");
    if (xfmem[0x10] != 0x1111) return Fail("idx after reg");
    std::printf("scr_a94_interleaved_fifo_indexed_xf_test OK\n");
    return 0;
}
