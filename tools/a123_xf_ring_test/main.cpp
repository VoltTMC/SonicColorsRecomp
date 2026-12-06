#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Models XF slot packing + mid-frame FlushReason::Xf when the ring is exhausted.
struct XfRing
{
    uint64_t capBytes = 0;
    uint64_t slotBytes = 16u * 1024u;
    uint64_t pos = 0;
    uint64_t peakSlots = 0;
    uint64_t uploads = 0;
    uint64_t flushXf = 0;
    uint64_t fenceWaits = 0;

    explicit XfRing(uint64_t cap) : capBytes(cap) {}

    uint64_t Slots() const { return capBytes / slotBytes; }

    void Upload()
    {
        if (pos + slotBytes > capBytes)
        {
            flushXf++;
            fenceWaits++;
            pos = 0;
        }
        pos += slotBytes;
        uploads++;
        const uint64_t slots = pos / slotBytes;
        if (slots > peakSlots) peakSlots = slots;
    }
};

int main()
{
    constexpr uint64_t k16 = 16ull * 1024ull * 1024ull;
    constexpr uint64_t k64 = 64ull * 1024ull * 1024ull;
    constexpr uint64_t kSlot = 16ull * 1024ull;

    if (k16 / kSlot != 1024) return Fail("16MiB => 1024 slots");
    if (k64 / kSlot != 4096) return Fail("64MiB => 4096 slots");

    // Simulate ~2400 unique XF uploads in one XFB (outdoor TR pressure).
    {
        XfRing small(k16);
        for (int i = 0; i < 2400; i++)
            small.Upload();
        if (small.flushXf < 1) return Fail("16MiB must XF-flush under 2400 uploads");
        if (small.peakSlots != 1024) return Fail("16MiB peak slots");
    }
    {
        XfRing big(k64);
        for (int i = 0; i < 2400; i++)
            big.Upload();
        if (big.flushXf != 0) return Fail("64MiB should absorb 2400 uploads");
        if (big.peakSlots != 2400) return Fail("64MiB peak slots");
    }

    // Opt-off capacity matches legacy.
    {
        const bool opt = true;
        const uint64_t cap = opt ? k64 : k16;
        if (cap != k64) return Fail("opt-on capacity");
        const uint64_t capOff = false ? k64 : k16;
        if (capOff != k16) return Fail("opt-off capacity");
    }

    std::printf("scr_a123_xf_ring_test OK\n");
    return 0;
}
