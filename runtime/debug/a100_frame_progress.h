#pragma once
// A100 — bounded guest→host frame-progress trace (transition / stall dump only).
#include <cstdint>

enum class A100Stage : uint8_t
{
    GxDisplayCopy = 1,
    XfbMemoryScheduled = 2,
    DisplayCopyComplete = 3,
    XfbStateUpdate = 4,
    ViObservesXfb = 5,
    ViRetrace = 6,
    HostPresent = 7,
    RetraceNotify = 8,
    IrqUpdate = 9,
    GuestWaitWake = 10,
    NextXfbProduced = 11,
};

struct A100FrameProgressSnapshot
{
    uint64_t seq = 0;
    uint64_t lastXfb = 0;
    uint64_t lastViField = 0;
    uint64_t lastPresent = 0;
    uint64_t lastViWaitEnter = 0;
    uint64_t lastViWaitExit = 0;
    uint64_t lastIrqExt = 0;
    uint32_t lastStage = 0;
    uint32_t viWaitEnters = 0;
    uint32_t viWaitExits = 0;
    uint32_t viWaitHostBacked = 0;
    uint32_t viWaitUncappedSkip = 0;
    uint32_t toXfbCount = 0;
    uint32_t presentCount = 0;
    uint32_t retraceEvents = 0;
    // Classification helpers at stall time.
    uint32_t caseHints = 0; // bit0=A production stop, bit1=B consume, bit2=C irq/wait, bit3=D inconsistency
};

void A100_OnStage(A100Stage stage, uint64_t xfbOrField, uint32_t extra = 0);
void A100_OnViWaitEnter(bool hostBacked, bool uncappedSkip);
void A100_OnViWaitExit();
void A100_OnToXfb(uint64_t xfbIndex, uint32_t addr);
void A100_OnPresent(uint64_t xfbIndex);
void A100_OnViRetrace(uint32_t fieldCount, bool diPending);
void A100_DumpStall(uint64_t lastPresentedXfb);
A100FrameProgressSnapshot A100_Snapshot();
bool A100_TraceEnabled();
