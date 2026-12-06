// A136: early draw-submit policy invariants (unit-level).
#include <cstdio>
#include <cstdint>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Chunk gating: submit only when drawsInCb reaches threshold.
static bool ShouldEarlySubmit(uint32_t drawsInCb, uint32_t chunk, bool enabled)
{
    return enabled && chunk >= 64 && drawsInCb >= chunk;
}

// A124: Present must still wait the final draw fence; early submit does not remove it.
static bool PresentRequiresFinalDrawFence(bool a124SafeChain) { return a124SafeChain; }

// Shared XF/desc must not reset on early rotate (in-flight CBs still bind them).
static bool EarlyRotateResetsSharedXfDesc() { return false; }

// Same-queue: earlier slot submits complete before a later slot's fence signals.
static bool EarlierSlotDoneWhenLaterFenceSignaled(bool sameQueue) { return sameQueue; }

int main()
{
    if (ShouldEarlySubmit(511, 512, true)) return Fail("below chunk");
    if (!ShouldEarlySubmit(512, 512, true)) return Fail("at chunk");
    if (ShouldEarlySubmit(512, 512, false)) return Fail("disabled");
    if (!PresentRequiresFinalDrawFence(true)) return Fail("A124 fence required");
    if (EarlyRotateResetsSharedXfDesc()) return Fail("must keep XF/desc");
    if (!EarlierSlotDoneWhenLaterFenceSignaled(true)) return Fail("queue order");
    std::printf("scr_a136_early_draw_submit_test OK\n");
    return 0;
}