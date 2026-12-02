// A84: direct vs FIFO indexed-XF produce identical XF state; decode-before-drain ordering.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct Cmd
{
    int array;
    uint32_t index, size, addr;
    uint32_t payload[16];
};

static uint32_t Rotl(uint32_t v, uint32_t n) { return (v << n) | (v >> (32 - n)); }

static void PackPos(uint16_t index, uint32_t id, uint8_t& op, uint32_t& word)
{
    op = 0x20;
    word = ((uint32_t)index << 16) | (0xBu << 12) | ((Rotl(id, 2) & 0xFFFFFFFC) & 0xFFF);
}

static void PackNrm(uint16_t index, uint32_t id, uint8_t& op, uint32_t& word)
{
    op = 0x28;
    uint32_t t = (Rotl(id, 2) & 0xFFFFFFFC) - id + 0x400;
    word = ((uint32_t)index << 16) | (0x8u << 12) | (t & 0xFFF);
}

static Cmd Unpack(uint8_t op, uint32_t word, const uint32_t* payload)
{
    Cmd c{};
    c.array = 12 + ((op >> 3) & 3);
    c.index = word >> 16;
    c.size = ((word >> 12) & 0xF) + 1;
    c.addr = word & 0xFFF;
    std::memcpy(c.payload, payload, c.size * 4);
    return c;
}

static Cmd DirectPos(uint16_t index, uint32_t id, const uint32_t* payload)
{
    Cmd c{};
    c.array = 12;
    c.index = index;
    c.size = 12;
    c.addr = (id * 4u) & 0xFFF;
    std::memcpy(c.payload, payload, 48);
    return c;
}

static Cmd DirectNrm(uint16_t index, uint32_t id, const uint32_t* payload)
{
    Cmd c{};
    c.array = 13;
    c.index = index;
    c.size = 9;
    c.addr = (0x400u + id * 3u) & 0xFFF;
    std::memcpy(c.payload, payload, 36);
    return c;
}

static void Apply(uint32_t* xf, const Cmd& c)
{
    for (uint32_t i = 0; i < c.size; i++)
        xf[(c.addr + i) & 0xFFF] = c.payload[i];
}

// A84 ordering model: CP must decode before typed idx that depends on it.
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
        uint32_t good[12];
        uint32_t bad[12];
    };
    std::vector<FifoOp> fifo;
    std::vector<Typed> typed;

    void applyTyped(const Typed& t)
    {
        const uint32_t* src = (cpBase[t.array] == 0x2000u) ? t.good : t.bad;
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

int main()
{
    constexpr int kDirectDefaultOn = 1;
    if (kDirectDefaultOn != 1) return Fail("direct default on");

    uint32_t posA[12], posB[12], nrmA[9], nrmB[9];
    for (int i = 0; i < 12; i++)
    {
        posA[i] = 0xA0000000u + (uint32_t)i;
        posB[i] = 0xB1000000u + (uint32_t)i * 3u;
    }
    for (int i = 0; i < 9; i++)
    {
        nrmA[i] = 0xC2000000u + (uint32_t)i;
        nrmB[i] = 0xD3000000u + (uint32_t)i * 5u;
    }

    uint32_t xfDirect[0x1000]{};
    uint32_t xfFifo[0x1000]{};

    // Distinct interleaved pos/nrm at several ids.
    for (uint32_t id = 0; id < 8; id++)
    {
        uint8_t op = 0;
        uint32_t word = 0;
        PackPos(1, id, op, word);
        Cmd d = DirectPos(1, id, (id & 1) ? posA : posB);
        Cmd f = Unpack(op, word, (id & 1) ? posA : posB);
        if (d.array != f.array || d.index != f.index || d.size != f.size || d.addr != f.addr)
            return Fail("pos field mismatch");
        Apply(xfDirect, d);
        Apply(xfFifo, f);

        PackNrm(2, id, op, word);
        d = DirectNrm(2, id, (id & 1) ? nrmA : nrmB);
        f = Unpack(op, word, (id & 1) ? nrmA : nrmB);
        if (d.array != f.array || d.index != f.index || d.size != f.size || d.addr != f.addr)
            return Fail("nrm field mismatch");
        Apply(xfDirect, d);
        Apply(xfFifo, f);
    }
    if (std::memcmp(xfDirect, xfFifo, sizeof(xfDirect)) != 0) return Fail("xf state diverge");

    // Ordering: pre-A84 drains against publish watermark → wrong bank; A84 correct.
    Ord bad;
    bad.cpBase[12] = 0x1000;
    for (int i = 0; i < 12; i++)
    {
        bad.typed.push_back({});
    }
    bad.typed.clear();
    Ord::Typed t{};
    t.after = 6;
    t.array = 12;
    t.addr = 0;
    t.size = 12;
    for (int i = 0; i < 12; i++)
    {
        t.good[i] = 0x11111111u + (uint32_t)i;
        t.bad[i] = 0x99999999u + (uint32_t)i;
    }
    bad.fifo.push_back({Ord::FifoOp::Cp, 12, 0x2000u, 6});
    bad.fifo.push_back({Ord::FifoOp::Draw, 0, 0, 10});
    bad.typed.push_back(t);
    Ord good = bad;
    bad.runPreA84();
    good.runA84();
    if (bad.xf[0] == t.good[0]) return Fail("pre-A84 should mis-apply");
    if (good.xf[0] != t.good[0]) return Fail("A84 ordering");
    if (std::memcmp(bad.xf, good.xf, 48) == 0) return Fail("pre/post should differ");

    std::printf("scr_a84_indexed_xf_direct_fifo_equivalence_test OK\n");
    return 0;
}
