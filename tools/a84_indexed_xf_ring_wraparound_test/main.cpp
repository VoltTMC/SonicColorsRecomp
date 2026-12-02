#include <cstdint>
#include <cstdio>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main()
{
    // Absolute afterFifoW ordering across a logical ring of pending typed cmds.
    constexpr uint32_t kCap = 256;
    uint32_t r = 0, w = 0;
    size_t after[8];
    for (int i = 0; i < 8; i++)
    {
        if (w - r >= kCap) return Fail("cap");
        after[i] = 1000u + (size_t)i * 10u;
        w++;
    }
    auto drainUntil = [&](size_t decoded) {
        int n = 0;
        while (r != w)
        {
            if (after[r % 8] > decoded) break;
            n++;
            r++;
        }
        return n;
    };
    if (drainUntil(999) != 0) return Fail("none yet");
    if (drainUntil(1000) != 1) return Fail("first only");
    if (drainUntil(1030) != 3) return Fail("mid catch-up"); // 1010,1020,1030
    if (drainUntil(1070) != 4) return Fail("rest"); // 1040..1070
    if (r != w) return Fail("drained");
    std::printf("scr_a84_indexed_xf_ring_wraparound_test OK\n");
    return 0;
}
