// A99: gpuSleep=1 is legitimate when ring empty, typed empty, gather complete.
#include <cstdint>
#include <cstdio>

struct Snap
{
    size_t localW = 0, ringW = 0, ringR = 0, decodedW = 0;
    uint32_t gather = 0, typedPending = 0;
    int gpuSleep = 0;
};

static bool LegitimateIdle(const Snap& s)
{
    return s.localW == s.ringW && s.ringW == s.ringR && s.ringR == s.decodedW && s.gather == 0 &&
           s.typedPending == 0 && s.gpuSleep == 1;
}

static bool FaultySleep(const Snap& s)
{
    // Sleeping while published/typed/gather work remains invisible to the consumer.
    if (s.gpuSleep != 1) return false;
    if (s.typedPending > 0) return true;
    if (s.ringW != s.ringR) return true;
    if (s.localW != s.ringW) return true; // unpublished gather bytes
    if (s.gather != 0 && s.localW != s.ringW) return true;
    return false;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    Snap ok{100, 100, 100, 100, 0, 0, 1};
    if (!LegitimateIdle(ok)) return Fail("drained idle");
    if (FaultySleep(ok)) return Fail("drained idle not faulty");

    Snap typed{100, 100, 100, 100, 0, 3, 1};
    if (!FaultySleep(typed)) return Fail("typed pending while sleep");

    Snap gap{108, 100, 100, 100, 8, 0, 1};
    if (!FaultySleep(gap)) return Fail("localW-ringW gap while sleep");

    Snap ring{120, 120, 100, 100, 0, 0, 1};
    if (!FaultySleep(ring)) return Fail("ring not drained while sleep");

    std::printf("scr_a99_idle_sleep_legitimate_test OK\n");
    return 0;
}
