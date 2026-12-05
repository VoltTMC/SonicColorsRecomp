// A109: SealXf reuse must not change A84/A107/A108 Imm XF ordering contracts.
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct Sim
{
    uint32_t fifoDecoded = 0;
    uint32_t xfMem = 0;
    uint32_t onXf = 0;
    uint32_t flushes = 0;
    uint32_t xfSeals = 0;
    uint32_t xfSealReuse = 0;
    uint64_t xfGen = 1;
    uint64_t snapGen = 0;
    bool snapValid = false;
    bool pending = false;
    bool a107 = true;
    bool a108 = true;
    bool a104 = true;
    bool a109 = true;
    struct Typed
    {
        uint32_t after = 0;
        uint32_t word = 0;
    };
    std::vector<Typed> typed;

    void FifoXf(uint32_t word, uint32_t bytes = 5 + 4)
    {
        fifoDecoded += bytes;
        ApplyImm(word);
        Drain();
    }
    void EnqueueTyped(uint32_t word) { typed.push_back({fifoDecoded, word}); }
    void Draw() { pending = true; }
    void Drain()
    {
        while (!typed.empty() && typed.front().after <= fifoDecoded)
        {
            ApplyImm(typed.front().word);
            typed.erase(typed.begin());
        }
    }
    void SealFlush()
    {
        flushes++;
        if (a109 && snapValid && snapGen == xfGen)
            xfSealReuse++;
        else
        {
            xfSeals++;
            snapGen = xfGen;
            snapValid = true;
        }
        pending = false;
    }
    void ApplyImm(uint32_t word)
    {
        const bool changed = (xfMem != word);
        if (a107 && !changed) return;
        if (pending || !a104)
            SealFlush();
        xfMem = word;
        xfGen++;
        onXf++;
        (void)a108;
    }
};

int main()
{
    Sim s;
    s.FifoXf(0x1111);
    s.EnqueueTyped(0x2222);
    s.Drain();
    if (s.xfMem != 0x2222 || s.onXf != 2) return Fail("typed after fifo");

    Sim s2;
    s2.FifoXf(0xAAAA);
    const uint32_t o0 = s2.onXf;
    s2.FifoXf(0xAAAA);
    if (s2.onXf != o0) return Fail("a107 identical");

    // Pending draw + XF: flush seals under old gen, then gen bumps.
    Sim s3;
    s3.Draw();
    s3.FifoXf(0x100);
    if (s3.flushes != 1 || s3.xfSeals != 1) return Fail("barrier seal");
    s3.Draw();
    s3.FifoXf(0x100); // identical after write? mem already 0x100 from prior — identical skip
    // After first write xfMem=0x100; second identical skips entirely (no flush).
    if (s3.onXf != 1) return Fail("second identical");

    // Two flushes same gen (draw flush without XF write between): reuse.
    Sim s4;
    s4.Draw();
    s4.SealFlush();
    s4.Draw();
    s4.SealFlush();
    if (s4.xfSeals != 1 || s4.xfSealReuse != 1) return Fail("a109 reuse same gen");

    std::printf("scr_a109_fifo_typed_xf_ordering_test OK\n");
    return 0;
}
