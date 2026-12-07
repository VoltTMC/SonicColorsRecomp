#pragma once
// A144: host walk of OSWakeupThread (guest 0x80343F80). Same queue links,
// READY state, priority run-queue and reschedule flag as the recompiled body.
#include "../cpu/ppc_context.h"

#include <cstdint>

inline constexpr uint32_t kGuestRunQueueBase = 0x807DAED0u;
inline constexpr uint32_t kGuestSchedOff = 0xFFFFA470u;     // >0 suspends SelectThread
inline constexpr uint32_t kGuestReschedOff = 0xFFFFA474u;
inline constexpr uint32_t kGuestPrioMapOff = 0xFFFFA478u;
inline constexpr uint32_t kGuestSwitchCbOff = 0xFFFF93B8u;
inline constexpr uint32_t kGuestCurrentThread = 0x800000E4u;
inline constexpr uint32_t kGuestCurrentContext = 0x800000D4u;
inline constexpr uint32_t kGuestIdleContext = 0x807DAFD0u;

// Bit for priority p: 1<<(31-p) for p in 0..31. Priority 0 is the MSB. p>=32 sets nothing.
inline uint32_t GuestOs_PrioBit(uint32_t prio)
{
    const uint32_t shift = (uint32_t)(~prio + 32u);
    return (shift & 0x20u) ? 0u : (1u << (shift & 31u));
}

// SelectThread(0) demotes a RUNNING thread only when its priority number is
// strictly worse (greater) than cntlzw(bitmap). Equal priority does not preempt.
inline bool GuestOs_MustYield(uint32_t prio, uint32_t bitmap)
{
    return (int32_t)prio > (int32_t)ppc_cntlzw(bitmap);
}

inline int GuestOs_OptOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// RUNNING thread -> READY, appended to RunQueue[priority], bitmap bit and reschedule flag set.
inline void GuestOs_DemoteRunning(uint8_t* base, uint32_t thread, uint32_t sda, uint32_t runBase)
{
    st16n(base, thread + 0x2C8u, 1);
    const uint32_t prio = ld32n(base, thread + 0x2D0u);
    const uint32_t slot = runBase + (ppc_rotl32(prio, 3) & 0xFFFFFFF8u);
    st32n(base, thread + 0x2DCu, slot);
    const uint32_t tail = ld32n(base, slot + 4u);
    if (tail == 0)
        st32n(base, slot, thread);
    else
        st32n(base, tail + 0x2E0u, thread);
    st32n(base, thread + 0x2E4u, tail);
    st32n(base, thread + 0x2E0u, 0);
    st32n(base, slot + 4u, thread);
    const uint32_t mapEa = sda + kGuestPrioMapOff;
    st32n(base, mapEa, ld32n(base, mapEa) | GuestOs_PrioBit(prio));
    st32n(base, sda + kGuestReschedOff, 1);
}

// loc_178: clear reschedule, unlink the head of the best ready queue, mark it RUNNING.
// bitmap must be nonzero. Sets *xerCa when the queue empties (the original addc).
inline uint32_t GuestOs_DequeueBest(uint8_t* base, uint32_t sda, uint32_t runBase, uint8_t* xerCa)
{
    st32n(base, sda + kGuestReschedOff, 0);
    const uint32_t bitmap = ld32n(base, sda + kGuestPrioMapOff);
    const uint32_t best = ppc_cntlzw(bitmap);
    const uint32_t slot = runBase + (ppc_rotl32(best, 3) & 0xFFFFFFF8u);
    const uint32_t thread = ld32n(base, slot);
    const uint32_t next = ld32n(base, thread + 0x2E0u);
    if (next == 0)
        st32n(base, slot + 4u, 0);
    else
        st32n(base, next + 0x2E4u, 0);
    st32n(base, slot, next);
    if (next == 0)
    {
        const uint32_t mapEa = sda + kGuestPrioMapOff;
        st32n(base, mapEa, ld32n(base, mapEa) & ~GuestOs_PrioBit(best));
        if (xerCa)
            *xerCa = ((uint32_t)(~best) + 32u) < (uint32_t)(~best) ? 1 : 0;
    }
    st32n(base, thread + 0x2DCu, 0);
    st16n(base, thread + 0x2C8u, 2);
    return thread;
}

// Returns whether this call set the reschedule flag (a thread joined a run queue).
inline bool GuestOs_WakeupQueue(uint8_t* base, uint32_t queueEa, uint32_t sda, uint32_t runBase)
{
    bool woke = false;
    for (;;)
    {
        const uint32_t thread = ld32n(base, queueEa);
        if (thread == 0) break;
        const uint32_t next = ld32n(base, thread + 0x2E0u);
        if (next == 0)
            st32n(base, queueEa + 4u, 0);
        else
            st32n(base, next + 0x2E4u, 0);
        st32n(base, queueEa, next);
        st16n(base, thread + 0x2C8u, 1);
        const int32_t suspend = (int32_t)ld32n(base, thread + 0x2CCu);
        if (suspend < 0) continue;

        const uint32_t prio = ld32n(base, thread + 0x2D0u);
        const uint32_t slot = runBase + (ppc_rotl32(prio, 3) & 0xFFFFFFF8u);
        st32n(base, thread + 0x2DCu, slot);
        const uint32_t tail = ld32n(base, slot + 4u);
        if (tail == 0)
            st32n(base, slot, thread);
        else
            st32n(base, tail + 0x2E0u, thread);
        st32n(base, thread + 0x2E4u, tail);
        st32n(base, thread + 0x2E0u, 0);
        st32n(base, slot + 4u, thread);

        const uint32_t shift = (uint32_t)(~prio + 32u);
        const uint32_t bit = (shift & 0x20u) ? 0u : (1u << (shift & 31u));
        const uint32_t mapEa = sda + kGuestPrioMapOff;
        st32n(base, mapEa, ld32n(base, mapEa) | bit);
        st32n(base, sda + kGuestReschedOff, 1);
        woke = true;
    }
    return woke;
}

// fn_80342E90: unlink a READY thread from its run queue. Clears the priority bit
// when that queue's head becomes null. Uses the priority still stored on the thread.
inline void GuestOs_UnlinkRun(uint8_t* base, uint32_t thread, uint32_t sda)
{
    const uint32_t next = ld32n(base, thread + 0x2E0u);
    const uint32_t queue = ld32n(base, thread + 0x2DCu);
    const uint32_t prev = ld32n(base, thread + 0x2E4u);
    if (next == 0)
        st32n(base, queue + 4u, prev);
    else
        st32n(base, next + 0x2E4u, prev);
    if (prev == 0)
        st32n(base, queue, next);
    else
        st32n(base, prev + 0x2E0u, next);
    if (ld32n(base, queue) == 0)
    {
        const uint32_t prio = ld32n(base, thread + 0x2D0u);
        const uint32_t mapEa = sda + kGuestPrioMapOff;
        st32n(base, mapEa, ld32n(base, mapEa) & ~GuestOs_PrioBit(prio));
    }
    st32n(base, thread + 0x2DCu, 0);
}

inline void GuestOs_EnqueueRunTail(uint8_t* base, uint32_t thread, uint32_t queue)
{
    const uint32_t tail = ld32n(base, queue + 4u);
    if (tail == 0)
        st32n(base, queue, thread);
    else
        st32n(base, tail + 0x2E0u, thread);
    st32n(base, thread + 0x2E4u, tail);
    st32n(base, thread + 0x2E0u, 0);
    st32n(base, queue + 4u, thread);
    st32n(base, thread + 0x2DCu, queue);
}

// fn_80342F40. r3 = thread, r4 = new effective priority.
// READY: unlink the old run queue, append on the new one, set the bit and reschedule.
// RUNNING: store the priority and set reschedule. Not queued.
// WAITING (state 4): reinsert into the same queue before the first strictly worse
// priority. Returns the word at [[thread+0x2F0]+8] when that pointer is set, else 0.
// Any other state returns 0 and does not store the priority.
inline uint32_t GuestOs_ChangeThreadPriority(uint8_t* base, uint32_t sda, uint32_t thread, uint32_t priority,
                                              uint32_t runBase = kGuestRunQueueBase)
{
    const uint32_t state = ld16n(base, thread + 0x2C8u);
    if (state == 1)
    {
        GuestOs_UnlinkRun(base, thread, sda);
        st32n(base, thread + 0x2D0u, priority);
        const uint32_t slot = runBase + (ppc_rotl32(priority, 3) & 0xFFFFFFF8u);
        GuestOs_EnqueueRunTail(base, thread, slot);
        const uint32_t mapEa = sda + kGuestPrioMapOff;
        st32n(base, mapEa, ld32n(base, mapEa) | GuestOs_PrioBit(priority));
        st32n(base, sda + kGuestReschedOff, 1);
        return 0;
    }
    if (state == 2)
    {
        st32n(base, sda + kGuestReschedOff, 1);
        st32n(base, thread + 0x2D0u, priority);
        return 0;
    }
    if (state != 4)
        return 0;

    const uint32_t next = ld32n(base, thread + 0x2E0u);
    const uint32_t prev = ld32n(base, thread + 0x2E4u);
    const uint32_t queue = ld32n(base, thread + 0x2DCu);
    if (next == 0)
        st32n(base, queue + 4u, prev);
    else
        st32n(base, next + 0x2E4u, prev);
    if (prev == 0)
        st32n(base, queue, next);
    else
        st32n(base, prev + 0x2E0u, next);
    st32n(base, thread + 0x2D0u, priority);

    uint32_t node = ld32n(base, queue);
    while (node != 0)
    {
        const uint32_t nodePrio = ld32n(base, node + 0x2D0u);
        if ((int32_t)nodePrio > (int32_t)priority)
            break;
        node = ld32n(base, node + 0x2E0u);
    }
    if (node == 0)
        GuestOs_EnqueueRunTail(base, thread, queue);
    else
    {
        const uint32_t before = ld32n(base, node + 0x2E4u);
        st32n(base, thread + 0x2E0u, node);
        st32n(base, node + 0x2E4u, thread);
        st32n(base, thread + 0x2E4u, before);
        if (before == 0)
            st32n(base, queue, thread);
        else
            st32n(base, before + 0x2E0u, thread);
        st32n(base, thread + 0x2DCu, queue);
    }
    const uint32_t mutex = ld32n(base, thread + 0x2F0u);
    if (mutex == 0)
        return 0;
    return ld32n(base, mutex + 8u);
}

// Walk the mutex list whose head pointer is thread+0x2F4. Each node holds a
// waiter thread at +0 and the next node at +0x10. Effective priority is the
// minimum of the base priority and those waiters' priorities.
inline uint32_t GuestOs_EffectivePriority(uint8_t* base, uint32_t thread)
{
    uint32_t eff = ld32n(base, thread + 0x2D4u);
    uint32_t node = ld32n(base, thread + 0x2F4u);
    while (node != 0)
    {
        const uint32_t waiter = ld32n(base, node);
        if (waiter != 0)
        {
            const uint32_t wp = ld32n(base, waiter + 0x2D0u);
            if ((int32_t)wp < (int32_t)eff)
                eff = wp;
        }
        node = ld32n(base, node + 0x10u);
    }
    return eff;
}

// fn_80344080 body after interrupts are off. Returns false only for a priority
// outside 0..31 (the caller must not have disabled interrupts in that case).
// A matching base priority leaves the queues alone. Otherwise stores the base
// priority and propagates effective-priority changes. *needSelect is set when
// the reschedule flag is non-zero afterwards.
inline bool GuestOs_SetThreadPriority(uint8_t* base, uint32_t sda, uint32_t thread, uint32_t priority,
                                      bool* needSelect, uint32_t runBase = kGuestRunQueueBase)
{
    if ((int32_t)priority < 0 || (int32_t)priority > 31)
        return false;
    if (ld32n(base, thread + 0x2D4u) != priority)
    {
        st32n(base, thread + 0x2D4u, priority);
        for (;;)
        {
            if ((int32_t)ld32n(base, thread + 0x2CCu) > 0)
                break;
            const uint32_t eff = GuestOs_EffectivePriority(base, thread);
            if (ld32n(base, thread + 0x2D0u) == eff)
                break;
            const uint32_t next = GuestOs_ChangeThreadPriority(base, sda, thread, eff, runBase);
            if (next == 0)
                break;
            thread = next;
        }
    }
    if (needSelect)
        *needSelect = ld32n(base, sda + kGuestReschedOff) != 0;
    return true;
}
