#pragma once
// A144: host walk of OSWakeupThread (guest 0x80343F80). Same queue links,
// READY state, priority run-queue and reschedule flag as the recompiled body.
#include "../cpu/ppc_context.h"

#include <cstdint>

inline constexpr uint32_t kGuestRunQueueBase = 0x807DAED0u;
inline constexpr uint32_t kGuestReschedOff = 0xFFFFA474u;
inline constexpr uint32_t kGuestPrioMapOff = 0xFFFFA478u;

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
