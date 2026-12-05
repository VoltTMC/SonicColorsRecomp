// A109: sealed resources remain valid until fence epoch completes; backpressure drains.
#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

struct Retain
{
    uint64_t geomEpoch = 0;
    uint64_t texEpoch = 0;
    uint64_t pipeEpoch = 0;
    bool live = true;
};

struct Lifetime
{
    uint64_t fenceEpoch = 1;
    std::vector<Retain> pending;
    uint32_t retired = 0;
    uint32_t discarded = 0;
    static constexpr size_t kCap = 4;

    void Seal()
    {
        if (pending.size() >= kCap)
            CompleteFence(); // backpressure: wait, never discard
        Retain r;
        r.geomEpoch = fenceEpoch;
        r.texEpoch = fenceEpoch;
        r.pipeEpoch = fenceEpoch;
        pending.push_back(r);
    }
    void CompleteFence()
    {
        for (Retain& r : pending)
        {
            if (!r.live) discarded++; // should never happen
            r.live = false;
            retired++;
        }
        pending.clear();
        fenceEpoch++;
    }
    bool AllLiveUntilFence() const
    {
        for (const Retain& r : pending)
            if (!r.live) return false;
        return true;
    }
};

int main()
{
    Lifetime L;
    L.Seal();
    L.Seal();
    if (!L.AllLiveUntilFence()) return Fail("live before fence");
    if (L.retired != 0) return Fail("no early retire");
    L.CompleteFence();
    if (L.retired != 2) return Fail("retire after fence");
    if (L.discarded != 0) return Fail("no discard");

    for (int i = 0; i < 10; i++)
        L.Seal();
    L.CompleteFence();
    if (L.discarded != 0) return Fail("backpressure no discard");
    if (L.pending.size() != 0) return Fail("drained");

    // Reset/shutdown with pending: complete fence (drain), never free live.
    Lifetime shut;
    shut.Seal();
    shut.Seal();
    shut.CompleteFence();
    if (shut.pending.size() != 0 || shut.discarded != 0) return Fail("shutdown drain");

    std::printf("scr_a109_resource_lifetime_test OK\n");
    return 0;
}
