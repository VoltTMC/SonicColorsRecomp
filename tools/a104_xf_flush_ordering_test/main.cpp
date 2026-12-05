#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Compact A84/A104 model: FIFO cases and typed idx XF share a watermarked drain order.
enum class OpKind { FifoXf, FifoDraw, TypedIdxXf };

struct Op
{
    OpKind kind;
    uint32_t xfWord = 0;
    uint32_t drawTag = 0;
};

struct Engine
{
    uint32_t xf0 = 0;
    bool pending = false;
    uint32_t pendingXf = 0;
    uint32_t pendingTag = 0;
    std::vector<std::pair<uint32_t, uint32_t>> submitted; // (drawTag, xfSnapshot)
    uint32_t flushNonEmpty = 0;
    uint32_t flushEmptySkipped = 0;

    void FlushIfPending()
    {
        if (!pending)
        {
            flushEmptySkipped++;
            return;
        }
        flushNonEmpty++;
        submitted.push_back({pendingTag, pendingXf});
        pending = false;
    }

    void FifoLoadXf(uint32_t word)
    {
        if (pending)
            FlushIfPending();
        else
            flushEmptySkipped++; // A104 empty skip (no Flush entry)
        xf0 = word;
    }

    void FifoDraw(uint32_t tag)
    {
        if (pending) FlushIfPending();
        pending = true;
        pendingXf = xf0;
        pendingTag = tag;
    }

    void TypedIdxXf(uint32_t word)
    {
        // A5h/A93: empty skip when no pending; otherwise barrier.
        if (pending)
            FlushIfPending();
        else
            flushEmptySkipped++;
        xf0 = word;
    }

    void Run(const std::vector<Op>& ops)
    {
        for (const Op& op : ops)
        {
            switch (op.kind)
            {
            case OpKind::FifoXf: FifoLoadXf(op.xfWord); break;
            case OpKind::FifoDraw: FifoDraw(op.drawTag); break;
            case OpKind::TypedIdxXf: TypedIdxXf(op.xfWord); break;
            }
        }
        if (pending) FlushIfPending();
    }
};

int main()
{
    // 1) Draw → FIFO XF → Draw: first draw seals old XF; second sees new.
    {
        Engine e;
        e.xf0 = 1;
        e.Run({
            {OpKind::FifoDraw, 0, 10},
            {OpKind::FifoXf, 2, 0},
            {OpKind::FifoDraw, 0, 20},
        });
        if (e.submitted.size() != 2) return Fail("draw/xf/draw count");
        if (e.submitted[0].first != 10 || e.submitted[0].second != 1) return Fail("first draw xf");
        if (e.submitted[1].first != 20 || e.submitted[1].second != 2) return Fail("second draw xf");
        if (e.flushNonEmpty != 2) return Fail("expected two nonempty");
    }

    // 2) Empty XF then typed idx then draw — no premature nonempty flush.
    {
        Engine e;
        e.Run({
            {OpKind::FifoXf, 5, 0},
            {OpKind::TypedIdxXf, 6, 0},
            {OpKind::FifoDraw, 0, 1},
        });
        if (e.submitted.size() != 1 || e.submitted[0].second != 6) return Fail("typed after empty");
        if (e.flushNonEmpty != 1) return Fail("one seal");
        if (e.flushEmptySkipped < 2) return Fail("empty skips");
    }

    // 3) Draw → typed idx → FIFO XF: typed drains pending; FIFO XF empty-skips.
    {
        Engine e;
        e.xf0 = 9;
        e.Run({
            {OpKind::FifoDraw, 0, 7},
            {OpKind::TypedIdxXf, 11, 0},
            {OpKind::FifoXf, 12, 0},
        });
        if (e.submitted.size() != 1 || e.submitted[0].second != 9) return Fail("typed drain old");
        if (e.xf0 != 12) return Fail("final xf");
        if (e.flushNonEmpty != 1) return Fail("single nonempty");
    }

    // 4) A84-style watermark: FIFO CP/draw bytes before typed apply (modelled as sequence).
    {
        Engine e;
        e.xf0 = 0;
        // Decode draw, then apply typed idx that was published after the draw watermark.
        e.Run({
            {OpKind::FifoDraw, 0, 3},
            {OpKind::TypedIdxXf, 4, 0},
        });
        if (e.submitted[0].second != 0) return Fail("watermark old xf");
        if (e.xf0 != 4) return Fail("watermark new xf");
    }

    // 5) Consecutive empty FIFO XF loads never invent nonempty flushes.
    {
        Engine e;
        e.Run({
            {OpKind::FifoXf, 1, 0},
            {OpKind::FifoXf, 2, 0},
            {OpKind::FifoXf, 3, 0},
        });
        if (e.flushNonEmpty != 0 || e.xf0 != 3) return Fail("triple empty");
    }

    std::printf("scr_a104_xf_flush_ordering_test OK\n");
    return 0;
}
