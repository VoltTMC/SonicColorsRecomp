// A85: typed tex/light cmds across ring wrap keep A84 watermark order.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    constexpr uint32_t kCap = 16;
    uint32_t r = 0, w = 0;
    struct Slot
    {
        size_t after;
        int array;
        uint32_t tag;
    };
    Slot ring[kCap];
    auto push = [&](size_t after, int array, uint32_t tag) {
        if (w - r >= kCap) return false;
        ring[w % kCap] = {after, array, tag};
        w++;
        return true;
    };
    auto drainUntil = [&](size_t decoded, uint32_t* out, int maxOut) {
        int n = 0;
        while (r != w && n < maxOut)
        {
            if (ring[r % kCap].after > decoded) break;
            out[n++] = ring[r % kCap].tag;
            r++;
        }
        return n;
    };

    // Fill past wrap with alternating tex(14)/light(15).
    for (int i = 0; i < 20; i++)
    {
        if (!push(100u + (size_t)i * 5u, (i & 1) ? 15 : 14, 0x80000000u + (uint32_t)i))
        {
            // ring full — expected after 16
            if (i < 16) return Fail("early full");
            break;
        }
    }
    if (w - r != kCap) return Fail("full");
    uint32_t got[16];
    if (drainUntil(99, got, 16) != 0) return Fail("none");
    if (drainUntil(100, got, 16) != 1 || got[0] != 0x80000000u) return Fail("first");
    if (drainUntil(175, got, 16) != 15) return Fail("rest"); // 105..175 = 15 more
    if (r != w) return Fail("drained");
    // After drain, wrap continues.
    if (!push(200, 14, 0xABCDEF01u)) return Fail("repush");
    if (drainUntil(200, got, 1) != 1 || got[0] != 0xABCDEF01u) return Fail("post-wrap");
    std::printf("scr_a85_indexed_xf_ring_wraparound_test OK\n");
    return 0;
}
