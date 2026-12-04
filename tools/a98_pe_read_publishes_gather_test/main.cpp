// A98: PE status read must publish incomplete gather so GPU can raise finish.
// Models the localW-vs-ringW gap observed at outdoor stalls (exactly 8 bytes).
#include <cstdint>
#include <cstdio>

static size_t s_localW = 0;
static size_t s_ringW = 0;
static size_t s_gather = 0;
static bool s_peFinish = false;

static void Gather(size_t n)
{
    s_localW += n;
    s_gather += n;
    if (s_gather >= 32)
    {
        s_gather &= 31;
        s_ringW = s_localW - s_gather; // publish complete groups only
    }
}

static void PublishPending()
{
    if (s_gather)
    {
        const size_t need = (32 - (s_gather & 31)) & 31;
        if (need) Gather(need);
    }
    s_ringW = s_localW;
    s_gather = 0;
}

static void GpuCatchUp()
{
    // Decode published bytes; pretend last published BP was PE finish.
    if (s_ringW > 0) s_peFinish = true;
}

static uint16_t PeReadStatus()
{
    PublishPending();
    GpuCatchUp();
    return s_peFinish ? 8 : 0;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // 24 bytes published, then 8-byte incomplete DrawDone remnant (matches hang gap).
    Gather(24);
    if (s_ringW != 0 || s_localW != 24) return Fail("pre");
    Gather(8); // now localW=32 would publish — use 8 after a published boundary
    // Reset to the observed shape: published caught up, 8 bytes pending.
    s_localW = 100;
    s_ringW = 92;
    s_gather = 8;
    s_peFinish = false;

    if (s_localW - s_ringW != 8) return Fail("gap");
    const uint16_t st = PeReadStatus();
    if (!(st & 8)) return Fail("finish not visible");
    if (s_localW != s_ringW) return Fail("still unpublished");
    std::printf("scr_a98_pe_read_publishes_gather_test OK\n");
    return 0;
}
