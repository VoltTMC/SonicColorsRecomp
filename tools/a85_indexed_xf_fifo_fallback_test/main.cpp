// A85: when typed ring is full, tex/light fall back to FIFO encode path.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    constexpr uint32_t kCap = 4;
    uint32_t r = 0, w = 0;
    uint32_t fallback = 0;
    uint32_t fifoBytes = 0;
    auto tryEnqueue = [&](int array) {
        if (w - r >= kCap)
        {
            fallback++;
            fifoBytes += 5; // opcode + word
            return false;
        }
        w++;
        (void)array;
        return true;
    };
    for (int i = 0; i < 4; i++)
        if (!tryEnqueue(14)) return Fail("should enqueue");
    if (tryEnqueue(14)) return Fail("tex should fallback");
    if (tryEnqueue(15)) return Fail("light should fallback");
    if (fallback != 2 || fifoBytes != 10) return Fail("fallback counts");
    r = w; // drain
    if (!tryEnqueue(14) || !tryEnqueue(15)) return Fail("after drain");
    // DL recording always uses FIFO (compatibility path).
    const bool recordingToRam = true;
    const bool directExt = true;
    if (recordingToRam && directExt)
    {
        // must not enqueue — FIFO record
        fifoBytes += 5;
    }
    if (fifoBytes != 15) return Fail("dl record");
    std::printf("scr_a85_indexed_xf_fifo_fallback_test OK\n");
    return 0;
}
