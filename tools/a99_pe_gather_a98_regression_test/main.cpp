// A99: keep A98 PE_Read16 publish+sync behaviour — incomplete gather must become visible.
#include <cstdint>
#include <cstdio>

static size_t s_localW = 0, s_ringW = 0, s_ringR = 0;
static uint32_t s_gather = 0;
static bool s_peFinish = false;
static uint32_t s_typedPending = 0;

static void PublishPending()
{
    if (s_gather)
    {
        const uint32_t need = (32 - (s_gather & 31)) & 31;
        s_localW += need;
        s_gather = 0;
    }
    s_ringW = s_localW;
}

static void SyncGpu()
{
    PublishPending();
    s_ringR = s_ringW;
    s_typedPending = 0;
    s_peFinish = true;
}

static uint16_t PeRead16()
{
    PublishPending();
    SyncGpu();
    return s_peFinish ? 8 : 0;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    s_localW = 100;
    s_ringW = 92;
    s_ringR = 92;
    s_gather = 8;
    s_peFinish = false;
    s_typedPending = 1;

    if ((PeRead16() & 8) == 0) return Fail("finish");
    if (s_localW != s_ringW || s_ringW != s_ringR) return Fail("watermarks");
    if (s_typedPending != 0) return Fail("typed");
    if (s_gather != 0) return Fail("gather");

    std::printf("scr_a99_pe_gather_a98_regression_test OK\n");
    return 0;
}
