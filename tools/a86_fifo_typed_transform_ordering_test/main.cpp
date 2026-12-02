// A86: A84 decode-before-drain with native transform apply after CP.
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct Ord
{
    uint32_t cpBase[16]{};
    uint32_t xf[0x1000]{};
    size_t decoded = 0;
    struct FifoOp
    {
        enum { Cp } kind;
        int array;
        uint32_t val;
        size_t nbytes;
    };
    struct Typed
    {
        size_t after;
        int array;
        uint32_t addr, size;
        uint32_t wantBase;
        uint32_t good[12];
        uint32_t bad[12];
    };
    std::vector<FifoOp> fifo;
    std::vector<Typed> typed;

    void apply(const Typed& t)
    {
        const uint32_t* src = (cpBase[t.array] == t.wantBase) ? t.good : t.bad;
        for (uint32_t i = 0; i < t.size; i++)
            xf[(t.addr + i) & 0xFFF] = src[i];
    }
    void drain()
    {
        while (!typed.empty() && typed.front().after <= decoded)
        {
            apply(typed.front());
            typed.erase(typed.begin());
        }
    }
    void decodeOne()
    {
        if (fifo.empty()) return;
        auto op = fifo.front();
        fifo.erase(fifo.begin());
        cpBase[op.array] = op.val;
        decoded += op.nbytes;
    }
    void runPre()
    {
        size_t W = decoded;
        for (auto& op : fifo) W += op.nbytes;
        while (!typed.empty() && typed.front().after <= W)
        {
            apply(typed.front());
            typed.erase(typed.begin());
        }
        while (!fifo.empty()) decodeOne();
    }
    void runA84()
    {
        while (!fifo.empty() || !typed.empty())
        {
            drain();
            if (fifo.empty()) break;
            decodeOne();
        }
        drain();
    }
};

int main()
{
    Ord bad;
    bad.cpBase[12] = 0x1000;
    bad.fifo.push_back({Ord::FifoOp::Cp, 12, 0x2000u, 6});
    Ord::Typed t{};
    t.after = 6;
    t.array = 12;
    t.addr = 0;
    t.size = 12;
    t.wantBase = 0x2000u;
    for (uint32_t i = 0; i < 12; i++)
    {
        t.good[i] = 0x11110000u + i;
        t.bad[i] = 0x99990000u + i;
    }
    bad.typed.push_back(t);
    Ord good = bad;
    bad.runPre();
    good.runA84();
    if (good.xf[0] != 0x11110000u) return Fail("A84 native apply");
    if (bad.xf[0] == good.xf[0]) return Fail("pre mis-order");
    std::printf("scr_a86_fifo_typed_transform_ordering_test OK\n");
    return 0;
}
