#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOptIn(const char* e) { return (e && e[0] && e[0] != '0') ? 1 : 0; }

static bool IsThreadAViWaitLr(uint32_t lr)
{
    return lr == 0x8063A4E8u || lr == 0x8063A218u;
}

static bool IsThreadBViWaitLr(uint32_t lr) { return lr == 0x8063A450u; }

// Separate A/B budgets: 2 synth then real; re-arm on new XFB or after real.
static bool TakeSynth(uint64_t xfb, uint64_t* arm, uint32_t* left)
{
    if (xfb != *arm)
    {
        *arm = xfb;
        *left = 2;
    }
    if (*left == 0) return false;
    --*left;
    return true;
}

static void AfterReal(uint32_t* left) { *left = 2; }

int main()
{
    if (ParseOptIn(nullptr) != 0) return Fail("a154 default off");
    if (ParseOptIn("0") != 0) return Fail("a154=0");
    if (ParseOptIn("1") != 1) return Fail("a154=1");

    if (!IsThreadAViWaitLr(0x8063A4E8u) || !IsThreadAViWaitLr(0x8063A218u))
        return Fail("thread A lrs");
    if (IsThreadAViWaitLr(0x8063A450u)) return Fail("B not A");
    if (!IsThreadBViWaitLr(0x8063A450u)) return Fail("thread B lr");
    if (IsThreadBViWaitLr(0x8063A4E8u)) return Fail("A not B");

    uint64_t armA = ~0ull, armB = ~0ull;
    uint32_t leftA = 0, leftB = 0;
    if (!TakeSynth(10, &armA, &leftA) || leftA != 1) return Fail("A synth1");
    if (!TakeSynth(10, &armB, &leftB) || leftB != 1) return Fail("B synth1 independent");
    if (!TakeSynth(10, &armA, &leftA) || leftA != 0) return Fail("A synth2");
    if (TakeSynth(10, &armA, &leftA)) return Fail("A real due");
    AfterReal(&leftA);
    if (!TakeSynth(10, &armA, &leftA)) return Fail("A rearm after real");
    if (!TakeSynth(11, &armA, &leftA) || leftA != 1) return Fail("A new xfb");
    if (leftB != 1) return Fail("B budget untouched by A");

    // Equal prio does not preempt — drain needs demote when selfPrio <= workerPrio.
    auto mustDemote = [](int selfPrio, int wPrio) {
        return selfPrio <= wPrio && wPrio < 31;
    };
    if (!mustDemote(14, 14)) return Fail("equal demote");
    if (!mustDemote(10, 14)) return Fail("better demote");
    if (mustDemote(20, 14)) return Fail("already worse");
    if (mustDemote(14, 31)) return Fail("no demote at 31");
    if (0x8063A480u == 0) return Fail("resume lr");

    std::printf("scr_a154_render_phase_burst_test OK\n");
    return 0;
}
