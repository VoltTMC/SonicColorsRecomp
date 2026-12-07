// A148: OSSetThreadPriority (0x80344080) and the queue update (0x80342F40).
#include "kernel/guest_os_sched.h"

#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    constexpr uint32_t kSda = 0x20000u;
    constexpr uint32_t kRun = 0x30000u;
    constexpr uint32_t kThread = 0x4000u;
    constexpr uint32_t kRunA = 0x4800u;
    constexpr uint32_t kWaitQ = 0x6000u;
    constexpr uint32_t kA = 0x6100u;
    constexpr uint32_t kB = 0x6200u;
    constexpr uint32_t kC = 0x6300u;
    constexpr uint32_t kMutex = 0x7000u;
    constexpr uint32_t kOwner = 0x7100u;
    std::vector<uint8_t> mem(0x80000u, 0);
    uint8_t* base = mem.data();

    auto slot = [](uint32_t prio) { return kRun + (ppc_rotl32(prio, 3) & 0xFFFFFFF8u); };

    // READY thread, alone on priority 10, moves to priority 4.
    st16n(base, kThread + 0x2C8, 1);
    st32n(base, kThread + 0x2D0, 10);
    st32n(base, kThread + 0x2DC, slot(10));
    st32n(base, slot(10), kThread);
    st32n(base, slot(10) + 4, kThread);
    st32n(base, kSda + kGuestPrioMapOff, GuestOs_PrioBit(10));
    if (GuestOs_ChangeThreadPriority(base, kSda, kThread, 4, kRun) != 0) return Fail("ready ret");
    if (ld32n(base, slot(10)) != 0 || ld32n(base, slot(10) + 4) != 0) return Fail("old runq");
    if (ld32n(base, slot(4)) != kThread || ld32n(base, slot(4) + 4) != kThread) return Fail("new runq");
    if (ld32n(base, kThread + 0x2D0) != 4 || ld32n(base, kThread + 0x2DC) != slot(4)) return Fail("ready prio");
    if (ld16n(base, kThread + 0x2C8) != 1) return Fail("ready state");
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(10)) != 0) return Fail("old bit");
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(4)) == 0) return Fail("new bit");
    if (ld32n(base, kSda + kGuestReschedOff) != 1) return Fail("ready resched");

    // RUNNING: priority changes, thread stays off the run queue.
    st16n(base, kRunA + 0x2C8, 2);
    st32n(base, kRunA + 0x2D0, 8);
    st32n(base, kSda + kGuestReschedOff, 0);
    if (GuestOs_ChangeThreadPriority(base, kSda, kRunA, 2, kRun) != 0) return Fail("run ret");
    if (ld32n(base, kRunA + 0x2D0) != 2 || ld32n(base, kRunA + 0x2DC) != 0) return Fail("running prio");
    if (ld32n(base, slot(2)) != 0) return Fail("running queued");
    if (ld32n(base, kSda + kGuestReschedOff) != 1) return Fail("running resched");

    // WAITING queue A(1) - C(5) - B(8). B moves to priority 3, before C.
    auto link3 = [&]() {
        st16n(base, kA + 0x2C8, 4);
        st16n(base, kB + 0x2C8, 4);
        st16n(base, kC + 0x2C8, 4);
        st32n(base, kA + 0x2D0, 1);
        st32n(base, kC + 0x2D0, 5);
        st32n(base, kB + 0x2D0, 8);
        st32n(base, kA + 0x2DC, kWaitQ);
        st32n(base, kB + 0x2DC, kWaitQ);
        st32n(base, kC + 0x2DC, kWaitQ);
        st32n(base, kWaitQ, kA);
        st32n(base, kWaitQ + 4, kB);
        st32n(base, kA + 0x2E0, kC);
        st32n(base, kC + 0x2E4, kA);
        st32n(base, kC + 0x2E0, kB);
        st32n(base, kB + 0x2E4, kC);
        st32n(base, kB + 0x2E0, 0);
        st32n(base, kA + 0x2E4, 0);
    };
    link3();
    st32n(base, kB + 0x2F0, kMutex);
    st32n(base, kMutex + 8, kOwner);
    if (GuestOs_ChangeThreadPriority(base, kSda, kB, 3, kRun) != kOwner) return Fail("propagate");
    if (ld32n(base, kWaitQ) != kA || ld32n(base, kA + 0x2E0) != kB) return Fail("insert head side");
    if (ld32n(base, kB + 0x2E0) != kC || ld32n(base, kC + 0x2E4) != kB) return Fail("insert before C");
    if (ld32n(base, kB + 0x2D0) != 3 || ld32n(base, kWaitQ + 4) != kC) return Fail("tail stays C");
    if (ld32n(base, kSda + kGuestReschedOff) != 1) return Fail("wait must not clear resched");

    // Other state: no store.
    st16n(base, kOwner + 0x2C8, 0);
    st32n(base, kOwner + 0x2D0, 9);
    if (GuestOs_ChangeThreadPriority(base, kSda, kOwner, 1, kRun) != 0) return Fail("other ret");
    if (ld32n(base, kOwner + 0x2D0) != 9) return Fail("other prio");

    // Effective priority takes the smallest waiter priority. The list head is a
    // pointer; the node stores the waiter at +0 and the next node at +0x10.
    constexpr uint32_t kNode = 0x7300u;
    st32n(base, kRunA + 0x2D4, 10);
    st32n(base, kRunA + 0x2F4, kNode);
    st32n(base, kNode, kA);
    st32n(base, kNode + 0x10, 0);
    st32n(base, kA + 0x2D0, 3);
    if (GuestOs_EffectivePriority(base, kRunA) != 3) return Fail("effective");

    // OSSetThreadPriority: out of range, matching base, and a real base change.
    bool need = true;
    if (GuestOs_SetThreadPriority(base, kSda, kRunA, 32, &need, kRun)) return Fail("range");
    st32n(base, kRunA + 0x2D4, 6);
    st32n(base, kRunA + 0x2D0, 6);
    st32n(base, kRunA + 0x2CC, 0);
    st32n(base, kRunA + 0x2F4, 0);
    st32n(base, kRunA + 0x304, 0);
    st16n(base, kRunA + 0x2C8, 2);
    st32n(base, kSda + kGuestReschedOff, 0);
    need = true;
    if (!GuestOs_SetThreadPriority(base, kSda, kRunA, 6, &need, kRun)) return Fail("same base");
    if (need) return Fail("same should not resched");
    if (ld32n(base, kRunA + 0x2D0) != 6) return Fail("same effective");
    need = false;
    if (!GuestOs_SetThreadPriority(base, kSda, kRunA, 1, &need, kRun)) return Fail("set");
    if (!need || ld32n(base, kRunA + 0x2D0) != 1 || ld32n(base, kRunA + 0x2D4) != 1) return Fail("set stored");

    // Suspended thread stores the base priority and does not change effective.
    st32n(base, kRunA + 0x2CC, 1);
    st32n(base, kRunA + 0x2D0, 1);
    st32n(base, kSda + kGuestReschedOff, 0);
    need = true;
    if (!GuestOs_SetThreadPriority(base, kSda, kRunA, 4, &need, kRun)) return Fail("suspend set");
    if (ld32n(base, kRunA + 0x2D4) != 4 || ld32n(base, kRunA + 0x2D0) != 1) return Fail("suspend keep");
    if (need) return Fail("suspend resched");

    std::printf("scr_a148_thread_priority_test OK\n");
    return 0;
}
