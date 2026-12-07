// A145: SelectThread yield rule, priority bitmap, and run-queue unlink (guest 0x80343140).
#include "kernel/guest_os_sched.h"

#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static void LinkReady(uint8_t* base, uint32_t thread, uint32_t prio, uint32_t sda, uint32_t run)
{
    st16n(base, thread + 0x2C8, 1);
    st32n(base, thread + 0x2D0, prio);
    st32n(base, thread + 0x2CC, 0);
    GuestOs_DemoteRunning(base, thread, sda, run);
}

int main()
{
    if (GuestOs_OptOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (GuestOs_OptOnUnlessZero("0") != 0) return Fail("opt out");
    if (GuestOs_OptOnUnlessZero("1") != 1) return Fail("opt on");

    if (GuestOs_PrioBit(0) != 0x80000000u) return Fail("bit0");
    if (GuestOs_PrioBit(14) != (1u << 17)) return Fail("bit14");
    if (GuestOs_PrioBit(31) != 1u) return Fail("bit31");
    if (GuestOs_PrioBit(32) != 0) return Fail("bit32");
    if (ppc_cntlzw(GuestOs_PrioBit(14)) != 14) return Fail("cntlzw");

    // Strictly worse priority yields. Equal or better does not.
    const uint32_t map14 = GuestOs_PrioBit(14);
    if (!GuestOs_MustYield(20, map14)) return Fail("worse yields");
    if (GuestOs_MustYield(14, map14)) return Fail("equal stays");
    if (GuestOs_MustYield(5, map14)) return Fail("better stays");
    if (GuestOs_MustYield(14, 0)) return Fail("empty bitmap does not yield");

    constexpr uint32_t kSda = 0x10000u;
    constexpr uint32_t kRun = 0x30000u;
    constexpr uint32_t kA = 0x4000u;
    constexpr uint32_t kB = 0x5000u;
    constexpr uint32_t kC = 0x6000u;
    std::vector<uint8_t> mem(0x40000u, 0);
    uint8_t* base = mem.data();

    LinkReady(base, kA, 14, kSda, kRun);
    LinkReady(base, kB, 14, kSda, kRun);
    const uint32_t slot14 = kRun + (ppc_rotl32(14, 3) & 0xFFFFFFF8u);
    if (ld32n(base, slot14) != kA || ld32n(base, slot14 + 4) != kB) return Fail("fifo");
    if (ld16n(base, kA + 0x2C8) != 1 || ld16n(base, kB + 0x2C8) != 1) return Fail("ready");

    LinkReady(base, kC, 5, kSda, kRun);
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(5)) == 0) return Fail("bit5");
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(14)) == 0) return Fail("bit14 stays");

    uint8_t ca = 0;
    const uint32_t first = GuestOs_DequeueBest(base, kSda, kRun, &ca);
    if (first != kC) return Fail("best is prio 5");
    if (ld16n(base, kC + 0x2C8) != 2) return Fail("running");
    if (ld32n(base, kC + 0x2DC) != 0) return Fail("unlinked");
    if (ld32n(base, kSda + kGuestReschedOff) != 0) return Fail("resched cleared");
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(5)) != 0) return Fail("bit5 cleared");
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(14)) == 0) return Fail("bit14 kept");
    if (ca != 1) return Fail("xer on empty prio");

    ca = 0;
    const uint32_t second = GuestOs_DequeueBest(base, kSda, kRun, &ca);
    if (second != kA) return Fail("same-prio head");
    if (ld32n(base, slot14) != kB) return Fail("second remains");
    if ((ld32n(base, kSda + kGuestPrioMapOff) & GuestOs_PrioBit(14)) == 0) return Fail("bit while queued");
    if (ca != 0) return Fail("xer unchanged while queued");

    const uint32_t third = GuestOs_DequeueBest(base, kSda, kRun, &ca);
    if (third != kB) return Fail("tail");
    if (ld32n(base, slot14) != 0 || ld32n(base, slot14 + 4) != 0) return Fail("queue empty");
    if (ld32n(base, kSda + kGuestPrioMapOff) != 0) return Fail("bitmap empty");

    // arg != 0 demotes even the best thread; the only ready thread is selected again.
    st16n(base, kA + 0x2C8, 2);
    st32n(base, kA + 0x2D0, 14);
    GuestOs_DemoteRunning(base, kA, kSda, kRun);
    if (GuestOs_MustYield(14, ld32n(base, kSda + kGuestPrioMapOff))) return Fail("equal does not yield");
    if (GuestOs_DequeueBest(base, kSda, kRun, &ca) != kA) return Fail("self select");
    if (ld16n(base, kA + 0x2C8) != 2) return Fail("self running");

    std::printf("scr_a145_select_thread_test OK\n");
    return 0;
}
