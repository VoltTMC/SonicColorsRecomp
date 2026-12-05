// A108: fused FIFO Imm XF must preserve A84 watermark + A107 identical skip ordering.
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

enum class Op : uint8_t { FifoXf, TypedXf, Draw };

struct Sim
{
    uint32_t fifoDecoded = 0;
    uint32_t xfMem = 0;
    uint32_t onXf = 0;
    uint32_t flushes = 0;
    uint32_t forcedWrites = 0;
    uint32_t compareWrites = 0;
    bool pending = false;
    bool a107 = true;
    bool a108 = true;
    bool a104 = true;
    struct Typed
    {
        uint32_t after = 0;
        uint32_t word = 0;
    };
    std::vector<Typed> typed;

    void FifoXf(uint32_t word, uint32_t bytes = 5 + 4)
    {
        fifoDecoded += bytes;
        ApplyImm(word, /*typed=*/false);
        Drain();
    }
    void EnqueueTyped(uint32_t word) { typed.push_back({fifoDecoded, word}); }
    void Draw() { pending = true; }
    void Drain()
    {
        while (!typed.empty() && typed.front().after <= fifoDecoded)
        {
            ApplyImm(typed.front().word, /*typed=*/true);
            typed.erase(typed.begin());
        }
    }
    void ApplyImm(uint32_t word, bool typedPath)
    {
        const bool changed = (xfMem != word);
        if (a107 && !changed) return; // A107 early-out
        const bool flushSkip = typedPath ? a107 : a104;
        if (pending || !flushSkip)
        {
            flushes++;
            pending = false;
        }
        xfMem = word;
        if (a108 && a107)
            forcedWrites++;
        else
            compareWrites++;
        onXf++;
    }
};

int main()
{
    // FIFO then typed: typed observes FIFO write.
    Sim s;
    s.FifoXf(0x1111);
    s.EnqueueTyped(0x2222);
    s.Drain();
    if (s.xfMem != 0x2222 || s.onXf != 2) return Fail("typed after fifo");
    if (s.forcedWrites != 2) return Fail("a108 forced on mutate");

    // Identical skip still wins under A108.
    Sim s2;
    s2.FifoXf(0xAAAA);
    s2.FifoXf(0xAAAA);
    if (s2.onXf != 1 || s2.forcedWrites != 1) return Fail("identical skip");

    // Pending + changed forces flush before Forced write.
    Sim s3;
    s3.FifoXf(0);
    s3.Draw();
    s3.FifoXf(1);
    if (s3.flushes != 1) return Fail("pending flush");

    // A84: typed waiting on watermark does not apply early.
    Sim s4;
    s4.EnqueueTyped(0xBEEF);
    if (s4.xfMem != 0) return Fail("typed waits for watermark");
    s4.FifoXf(0x10); // advances decoded; Drain applies typed after fifo
    if (s4.xfMem != 0xBEEF) return Fail("typed after watermark");

    std::printf("scr_a108_fifo_typed_xf_ordering_test OK\n");
    return 0;
}
