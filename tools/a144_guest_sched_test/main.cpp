// A144: OSWakeupThread queue walk (guest 0x80343F80) on a fake guest RAM image.
#include "kernel/guest_os_sched.h"

#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt out");

    constexpr uint32_t kSda = 0x10000u;
    constexpr uint32_t kRun = 0x30000u;
    constexpr uint32_t kQueue = 0x1000u;
    constexpr uint32_t kThread = 0x4000u;
    constexpr uint32_t kThread2 = 0x5000u;
    std::vector<uint8_t> mem(0x40000u, 0);
    uint8_t* base = mem.data();

    st32n(base, kQueue, kThread);
    st32n(base, kQueue + 4, kThread);
    st32n(base, kThread + 0x2D0, 14);
    st32n(base, kThread + 0x2CC, 0);
    st16n(base, kThread + 0x2C8, 4);

    // Second waiter is suspended (negative): unlinked, not run-queued.
    st32n(base, kThread + 0x2E0, kThread2);
    st32n(base, kThread2 + 0x2E4, kThread);
    st32n(base, kQueue + 4, kThread2);
    st32n(base, kThread2 + 0x2D0, 5);
    st32n(base, kThread2 + 0x2CC, 0xFFFFFFFFu);
    st16n(base, kThread2 + 0x2C8, 4);

    if (!GuestOs_WakeupQueue(base, kQueue, kSda, kRun)) return Fail("woke");
    if (ld32n(base, kQueue) != 0 || ld32n(base, kQueue + 4) != 0) return Fail("queue empty");
    if (ld16n(base, kThread + 0x2C8) != 1) return Fail("ready");
    if (ld16n(base, kThread2 + 0x2C8) != 1) return Fail("suspended still marked");
    const uint32_t slot = kRun + (ppc_rotl32(14, 3) & 0xFFFFFFF8u);
    if (ld32n(base, slot) != kThread || ld32n(base, slot + 4) != kThread) return Fail("runq");
    if (ld32n(base, kThread + 0x2DC) != slot) return Fail("tqueue");
    if (ld32n(base, kRun + (ppc_rotl32(5, 3) & 0xFFFFFFF8u)) != 0) return Fail("no suspend enqueue");
    const uint32_t shift = (uint32_t)(~14u + 32u);
    const uint32_t bit = 1u << (shift & 31u);
    if ((ld32n(base, kSda + kGuestPrioMapOff) & bit) == 0) return Fail("bitmap");
    if (ld32n(base, kSda + kGuestReschedOff) != 1) return Fail("resched");

    // Empty queue does not clear an existing reschedule flag.
    if (GuestOs_WakeupQueue(base, kQueue, kSda, kRun)) return Fail("empty woke");
    if (ld32n(base, kSda + kGuestReschedOff) != 1) return Fail("flag sticky");

    std::printf("scr_a144_guest_sched_test OK\n");
    return 0;
}
