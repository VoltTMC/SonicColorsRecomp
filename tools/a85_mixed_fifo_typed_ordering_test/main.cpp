// A85: A84 decode-before-drain with tex/light typed banks + interleaved CP.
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
        enum { Cp, Draw } kind;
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
        uint32_t good[16];
        uint32_t bad[16];
    };
    std::vector<FifoOp> fifo;
    std::vector<Typed> typed;

    void applyTyped(const Typed& t)
    {
        const uint32_t* src = (cpBase[t.array] == t.wantBase) ? t.good : t.bad;
        for (uint32_t i = 0; i < t.size; i++)
            xf[(t.addr + i) & 0xFFF] = src[i];
    }
    void drain()
    {
        while (!typed.empty() && typed.front().after <= decoded)
        {
            applyTyped(typed.front());
            typed.erase(typed.begin());
        }
    }
    void decodeOne()
    {
        if (fifo.empty()) return;
        FifoOp op = fifo.front();
        fifo.erase(fifo.begin());
        if (op.kind == FifoOp::Cp) cpBase[op.array] = op.val;
        decoded += op.nbytes;
    }
    void runPreA84()
    {
        size_t W = decoded;
        for (auto& op : fifo) W += op.nbytes;
        while (!typed.empty() && typed.front().after <= W)
        {
            applyTyped(typed.front());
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

static Ord::Typed MakeT(size_t after, int array, uint32_t addr, uint32_t size, uint32_t wantBase,
                        uint32_t tag)
{
    Ord::Typed t{};
    t.after = after;
    t.array = array;
    t.addr = addr;
    t.size = size;
    t.wantBase = wantBase;
    for (uint32_t i = 0; i < size; i++)
    {
        t.good[i] = 0x11110000u + tag + i;
        t.bad[i] = 0x99990000u + tag + i;
    }
    return t;
}

int main()
{
    Ord bad;
    bad.cpBase[14] = 0x1000;
    bad.cpBase[15] = 0x1000;
    bad.fifo.push_back({Ord::FifoOp::Cp, 14, 0x2000u, 6});
    bad.fifo.push_back({Ord::FifoOp::Cp, 15, 0x2000u, 6});
    bad.fifo.push_back({Ord::FifoOp::Draw, 0, 0, 10});
    bad.typed.push_back(MakeT(6, 14, 0x10, 12, 0x2000u, 0xA0));
    bad.typed.push_back(MakeT(12, 15, 0x600, 16, 0x2000u, 0xB0));
    Ord good = bad;
    bad.runPreA84();
    good.runA84();
    if (good.xf[0x10] != 0x111100A0u) return Fail("tex A84");
    if (good.xf[0x600] != 0x111100B0u) return Fail("light A84");
    if (bad.xf[0x10] == good.xf[0x10]) return Fail("pre should mis-apply tex");
    if (bad.xf[0x600] == good.xf[0x600]) return Fail("pre should mis-apply light");

    // Alternating banks; later FIFO must not apply early.
    Ord alt;
    alt.cpBase[14] = 0x2000;
    alt.cpBase[15] = 0x2000;
    alt.fifo.push_back({Ord::FifoOp::Cp, 14, 0x3000u, 5});
    alt.fifo.push_back({Ord::FifoOp::Cp, 15, 0x4000u, 5});
    alt.typed.push_back(MakeT(5, 14, 0x20, 8, 0x3000u, 0xC0));
    alt.typed.push_back(MakeT(10, 15, 0x610, 16, 0x4000u, 0xD0));
    Ord altBad = alt;
    Ord altGood = alt;
    altBad.runPreA84();
    altGood.runA84();
    if (altGood.xf[0x20] != 0x111100C0u) return Fail("alt tex");
    if (altGood.xf[0x610] != 0x111100D0u) return Fail("alt light");
    if (altBad.xf[0x20] == altGood.xf[0x20]) return Fail("alt pre/post tex");

    std::printf("scr_a85_mixed_fifo_typed_ordering_test OK\n");
    return 0;
}
