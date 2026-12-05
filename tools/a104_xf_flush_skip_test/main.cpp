#include <cstdlib>
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct XfMem
{
    uint32_t words[0x1000]{};
};

struct DrawBatch
{
    const uint32_t* xf = nullptr;
    uint32_t xf0 = 0;
    uint32_t indices = 0;
};

// Mirrors renderer Flush / HasPendingDraw contracts used by FIFO LoadXF (A104).
struct Host
{
    XfMem xf{};
    std::vector<DrawBatch> pending;
    std::vector<DrawBatch> submitted;
    uint32_t flushCalls = 0;
    uint32_t emptyFlushes = 0;
    uint32_t nonEmptyFlushes = 0;
    bool flushSkipOpt = true;

    bool HasPendingDraw() const { return !pending.empty() && pending[0].indices != 0; }

    void QueueDraw(uint32_t indices)
    {
        if (pending.empty()) pending.push_back({});
        pending[0].xf = xf.words; // live pointer — sealed only at Flush
        pending[0].indices += indices;
    }

    void Flush()
    {
        flushCalls++;
        if (!HasPendingDraw())
        {
            emptyFlushes++;
            pending.clear();
            return;
        }
        nonEmptyFlushes++;
        DrawBatch b = pending[0];
        b.xf0 = b.xf ? b.xf[0] : 0;
        submitted.push_back(b);
        pending.clear();
    }

    // Ordinary FIFO 0x10 LoadXF: A104 skip empty Flush when opt on.
    void ApplyFifoLoadXf(uint32_t addr, uint32_t count, const uint32_t* payload)
    {
        if (HasPendingDraw() || !flushSkipOpt)
            Flush();
        for (uint32_t i = 0; i < count; i++)
            xf.words[(addr + i) & 0xFFF] = payload[i];
    }

    // Indexed XF keeps its own A5h empty-skip rule (independent of A104).
    void ApplyIndexedXf(uint32_t addr, uint32_t count, const uint32_t* payload, bool playbackOpt)
    {
        if (playbackOpt && !HasPendingDraw())
        {
            // empty skip
        }
        else
            Flush();
        for (uint32_t i = 0; i < count; i++)
            xf.words[(addr + i) & 0xFFF] = payload[i];
    }
};

static void Be32Store(uint8_t* p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t Be32Load(const uint8_t* p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static void ReplayFifoLoadXf(Host& h, const uint8_t* cmd, size_t bytes)
{
    if (bytes < 9 || cmd[0] != 0x10) std::abort();
    const uint32_t w = Be32Load(cmd + 1);
    const uint32_t count = ((w >> 16) & 0xF) + 1;
    const uint32_t addr = w & 0xFFFF;
    if (bytes != 5 + count * 4) std::abort();
    uint32_t payload[16]{};
    for (uint32_t i = 0; i < count; i++) payload[i] = Be32Load(cmd + 5 + i * 4);
    h.ApplyFifoLoadXf(addr, count, payload);
}

int main()
{
    // 1) No pending geometry: skip the empty flush, keep the authoritative XF write.
    {
        Host h;
        const uint32_t payload[2] = {0x1000u, 0x1001u};
        h.ApplyFifoLoadXf(0, 2, payload);
        if (h.flushCalls != 0) return Fail("empty XF load should skip flush");
        if (h.xf.words[0] != 0x1000u || h.xf.words[1] != 0x1001u) return Fail("xf payload write");
        h.QueueDraw(3);
        h.Flush();
        if (h.submitted.size() != 1 || h.submitted[0].xf0 != 0x1000u) return Fail("draw after empty skip");
    }

    // 2) Pending geometry must still drain under the old XF state.
    {
        Host h;
        h.xf.words[0] = 0xAAAAu;
        h.QueueDraw(6);
        const uint32_t payload[1] = {0xBBBBu};
        h.ApplyFifoLoadXf(0, 1, payload);
        if (h.nonEmptyFlushes != 1) return Fail("pending XF must flush");
        if (h.submitted.size() != 1 || h.submitted[0].xf0 != 0xAAAAu) return Fail("pending draw old XF");
        if (h.xf.words[0] != 0xBBBBu) return Fail("new XF committed after flush");
        h.QueueDraw(3);
        h.Flush();
        if (h.submitted.back().xf0 != 0xBBBBu) return Fail("next draw new XF");
    }

    // 3) Multiple XF loads between draws: only the first drains geometry.
    {
        Host h;
        h.xf.words[0] = 1;
        h.QueueDraw(4);
        const uint32_t a[1] = {2};
        const uint32_t b[1] = {3};
        h.ApplyFifoLoadXf(0, 1, a);
        h.ApplyFifoLoadXf(0, 1, b);
        if (h.flushCalls != 1 || h.nonEmptyFlushes != 1) return Fail("second empty XF load should not flush");
        if (h.submitted[0].xf0 != 1 || h.xf.words[0] != 3) return Fail("coalesced XF writes");
    }

    // 4) Identical payload still needs the barrier when geometry is pending.
    {
        Host h;
        h.xf.words[0] = 0x55u;
        h.QueueDraw(2);
        const uint32_t same[1] = {0x55u};
        h.ApplyFifoLoadXf(0, 1, same);
        if (h.nonEmptyFlushes != 1) return Fail("identical XF payload still flushes with pending draw");
    }

    // 5) FIFO packet replay follows the same contract as the helper path.
    {
        Host h;
        uint8_t cmd[13]{};
        cmd[0] = 0x10;
        Be32Store(cmd + 1, (1u << 16) | 0u); // count=2, addr=0
        Be32Store(cmd + 5, 0x1234u);
        Be32Store(cmd + 9, 0x5678u);
        ReplayFifoLoadXf(h, cmd, sizeof(cmd));
        if (h.flushCalls != 0) return Fail("FIFO replay empty skip");
        if (h.xf.words[0] != 0x1234u || h.xf.words[1] != 0x5678u) return Fail("FIFO replay payload");
    }

    // 6) Opt off restores legacy always-Flush (A103 / baseline behaviour).
    {
        Host h;
        h.flushSkipOpt = false;
        const uint32_t payload[1] = {9};
        h.ApplyFifoLoadXf(0, 1, payload);
        if (h.flushCalls != 1 || h.emptyFlushes != 1) return Fail("opt-off must empty-flush");
        if (h.xf.words[0] != 9) return Fail("opt-off xf write");
    }

    // 7) Mixed batches: geometry A, XF, geometry B keep order + XF snapshots.
    {
        Host h;
        h.xf.words[0] = 10;
        h.QueueDraw(2);
        const uint32_t mid[1] = {20};
        h.ApplyFifoLoadXf(0, 1, mid);
        h.QueueDraw(5);
        h.Flush();
        if (h.submitted.size() != 2) return Fail("mixed batch count");
        if (h.submitted[0].xf0 != 10 || h.submitted[0].indices != 2) return Fail("batch A");
        if (h.submitted[1].xf0 != 20 || h.submitted[1].indices != 5) return Fail("batch B");
    }

    // 8) Overlapping XF ranges: later write wins; empty skips stay empty.
    {
        Host h;
        const uint32_t a[2] = {1, 2};
        const uint32_t b[2] = {3, 4};
        h.ApplyFifoLoadXf(0, 2, a);
        h.ApplyFifoLoadXf(1, 2, b); // overlaps word 1
        if (h.flushCalls != 0) return Fail("overlap empty");
        if (h.xf.words[0] != 1 || h.xf.words[1] != 3 || h.xf.words[2] != 4) return Fail("overlap words");
    }

    // 9) Indexed XF then ordinary XF: pending drain once, then empty skip.
    {
        Host h;
        h.xf.words[0] = 0;
        h.QueueDraw(3);
        const uint32_t idx[1] = {11};
        const uint32_t imm[1] = {12};
        h.ApplyIndexedXf(0, 1, idx, true);
        h.ApplyFifoLoadXf(0, 1, imm);
        if (h.nonEmptyFlushes != 1 || h.flushCalls != 1) return Fail("idx then imm flush");
        if (h.submitted[0].xf0 != 0 || h.xf.words[0] != 12) return Fail("idx/imm state");
    }

    // 10) Display-list resident 0x10 uses the same Apply contract (modelled).
    {
        Host h;
        uint8_t dl[9]{};
        dl[0] = 0x10;
        Be32Store(dl + 1, (0u << 16) | 4u); // count=1 addr=4
        Be32Store(dl + 5, 0xD1u);
        ReplayFifoLoadXf(h, dl, sizeof(dl));
        if (h.flushCalls != 0 || h.xf.words[4] != 0xD1u) return Fail("DL 0x10");
    }

    std::printf("scr_a104_xf_flush_skip_test OK\n");
    return 0;
}
