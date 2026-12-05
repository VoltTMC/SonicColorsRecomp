// A107: Imm XF FIFO/typed ordering + identical skip must not reorder vs draws.
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

enum class Op : uint8_t { FifoXf, TypedXf, Draw, Flush };

struct Step
{
    Op op;
    uint32_t xfWord = 0;
    bool pending = false;
};

// Simplified A84 watermark: typed applies only after fifoDecoded >= afterFifoW.
struct Sim
{
    uint32_t fifoDecoded = 0;
    uint32_t xfMem = 0;
    uint32_t onXf = 0;
    uint32_t flushes = 0;
    bool pending = false;
    bool a107 = true;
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
    void EnqueueTyped(uint32_t word)
    {
        typed.push_back({fifoDecoded, word});
    }
    void Draw() { pending = true; }
    void Drain()
    {
        while (!typed.empty() && typed.front().after <= fifoDecoded)
        {
            ApplyImm(typed.front().word, /*typed=*/true);
            typed.erase(typed.begin());
        }
    }
    void ApplyImm(uint32_t word, bool typed)
    {
        // A107 early identical short-circuit: no Flush / WriteWords / OnXF.
        const bool changed = (xfMem != word);
        if (a107 && !changed) return;
        const bool flushSkip = typed ? a107 : a104;
        if (pending || !flushSkip) { flushes++; pending = false; }
        xfMem = word;
        onXf++;
    }
};

int main()
{
    // Typed XF after FIFO XF: typed must observe FIFO write first when afterFifoW catches up.
    Sim s;
    s.FifoXf(0x1111);
    s.EnqueueTyped(0x2222);
    if (s.xfMem != 0x1111) return Fail("fifo applied immediately");
    if (s.onXf != 1) return Fail("first OnXF");
    // No more FIFO — typed afterFifoW == current decoded ⇒ drain applies.
    s.Drain();
    if (s.xfMem != 0x2222 || s.onXf != 2) return Fail("typed after fifo");

    // Identical typed then FIFO same word: second OnXF skipped under A107.
    Sim s2;
    s2.FifoXf(0xAAAA);
    s2.EnqueueTyped(0xAAAA);
    s2.Drain();
    if (s2.onXf != 1) return Fail("identical typed skips OnXF");
    if (s2.xfMem != 0xAAAA) return Fail("mem still set");

    // Pending draw forces flush before *changed* XF.
    Sim s3;
    s3.FifoXf(0x0);
    s3.Draw();
    s3.FifoXf(0x1);
    if (s3.flushes != 1) return Fail("pending forces flush on change");

    // Identical while pending: early short-circuit must not flush.
    Sim s3b;
    s3b.FifoXf(0x42);
    s3b.Draw();
    const uint32_t fl = s3b.flushes;
    s3b.FifoXf(0x42);
    if (s3b.flushes != fl) return Fail("identical pending must not flush");
    if (s3b.onXf != 1) return Fail("identical pending no second OnXF");
    if (!s3b.pending) return Fail("pending preserved across identical XF");

    // A107 off: identical still calls OnXF (and may flush when empty skip off path uses a104).
    Sim s4;
    s4.a107 = false;
    s4.FifoXf(0xBEEF);
    s4.FifoXf(0xBEEF);
    if (s4.onXf != 2) return Fail("a107 off always OnXF");

    std::printf("scr_a107_fifo_typed_xf_ordering_test OK\n");
    return 0;
}