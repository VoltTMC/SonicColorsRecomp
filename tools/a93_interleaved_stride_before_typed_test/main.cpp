// A93: FIFO stride change before typed must be observed (ea uses stride).
#include <cstdint>
#include <cstdio>
#include <vector>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }

struct Ord {
    uint32_t cpBase[16]{};
    uint32_t cpStride[16]{};
    uint32_t xf[0x1000]{};
    size_t decoded = 0;
    struct FifoOp { enum { CpBase, CpStride, Draw } kind; int array; uint32_t val; size_t nbytes; };
    struct Typed {
        size_t after; int array; uint32_t addr, size, index;
        uint32_t wantBase, wantStride;
        uint32_t good[16]; uint32_t bad[16];
    };
    std::vector<FifoOp> fifo;
    std::vector<Typed> typed;
    void applyTyped(const Typed& t) {
        const bool ok = cpBase[t.array] == t.wantBase && cpStride[t.array] == t.wantStride;
        const uint32_t* src = ok ? t.good : t.bad;
        for (uint32_t i = 0; i < t.size; i++) xf[(t.addr + i) & 0xFFF] = src[i];
    }
    void drain() {
        while (!typed.empty() && typed.front().after <= decoded) {
            applyTyped(typed.front()); typed.erase(typed.begin());
        }
    }
    void decodeOne() {
        if (fifo.empty()) return;
        FifoOp op = fifo.front(); fifo.erase(fifo.begin());
        if (op.kind == FifoOp::CpBase) cpBase[op.array] = op.val;
        else if (op.kind == FifoOp::CpStride) cpStride[op.array] = op.val;
        decoded += op.nbytes;
    }
    void runPreA84() {
        size_t W = decoded; for (auto& op : fifo) W += op.nbytes;
        while (!typed.empty() && typed.front().after <= W) {
            applyTyped(typed.front()); typed.erase(typed.begin());
        }
        while (!fifo.empty()) decodeOne();
    }
    void runA84() {
        while (!fifo.empty() || !typed.empty()) {
            drain(); if (fifo.empty()) break; decodeOne();
        }
        drain();
    }
};
static Ord::Typed MakeT(size_t after, int array, uint32_t addr, uint32_t size, uint32_t index,
                        uint32_t wantBase, uint32_t wantStride, uint32_t tag) {
    Ord::Typed t{};
    t.after = after; t.array = array; t.addr = addr; t.size = size; t.index = index;
    t.wantBase = wantBase; t.wantStride = wantStride;
    for (uint32_t i = 0; i < size; i++) { t.good[i] = 0x11110000u + tag + i; t.bad[i] = 0x99990000u + tag + i; }
    return t;
}

int main() {
    Ord bad;
    bad.cpBase[14] = 0x2000; bad.cpStride[14] = 16; // stale stride
    bad.fifo.push_back({Ord::FifoOp::CpStride, 14, 48u, 6});
    bad.fifo.push_back({Ord::FifoOp::Draw, 0, 0, 8});
    bad.typed.push_back(MakeT(6, 14, 0x20, 12, 1, 0x2000u, 48u, 0xC0));
    Ord good = bad;
    bad.runPreA84(); good.runA84();
    if (good.xf[0x20] != 0x111100C0u) return Fail("stride A84");
    if (bad.xf[0x20] == good.xf[0x20]) return Fail("pre mis stride");
    std::printf("scr_a93_interleaved_stride_before_typed_test OK\n");
    return 0;
}
