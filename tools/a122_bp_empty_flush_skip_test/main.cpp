#include <cstdint>
#include <cstdio>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrors GX_ApplyBpWord Flush gate + A122 empty-skip (Commit/OnBP always run).
enum class BpClass : uint8_t
{
    Ordinary = 0,
    Special = 1,
    Trigger = 2,
};

struct Host
{
    uint32_t bp[0x100]{};
    uint8_t valid[0x100]{};
    uint32_t pendingIndices = 0;
    uint32_t flushCalls = 0;
    uint32_t emptyFlushes = 0;
    uint32_t nonEmptyFlushes = 0;
    uint32_t flushSkips = 0;
    uint32_t commits = 0;
    uint32_t onBpCalls = 0;
    uint32_t sideEffects = 0;
    bool emptyFlushSkipOpt = true;

    bool HasPendingDraw() const { return pendingIndices != 0; }

    void QueueDraw(uint32_t indices) { pendingIndices += indices; }

    void Flush()
    {
        flushCalls++;
        if (!HasPendingDraw())
        {
            emptyFlushes++;
            return;
        }
        nonEmptyFlushes++;
        pendingIndices = 0;
    }

    BpClass Classify(uint32_t reg) const
    {
        if (reg == 0x52 || reg == 0x65 || reg == 0x66 || reg == 0x45 || reg == 0x47 || reg == 0x48)
            return BpClass::Trigger;
        if (reg >= 0xE0 && reg <= 0xE7)
            return BpClass::Special;
        return BpClass::Ordinary;
    }

    void ApplyBpWord(uint32_t word)
    {
        const uint32_t reg = (word >> 24) & 0xFF;
        const uint32_t nv = word & 0xFFFFFF;
        const uint32_t old = bp[reg];
        const bool special = Classify(reg) != BpClass::Ordinary;
        const bool wasValid = valid[reg] != 0;

        // A5b: identical ordinary nop
        if (nv == old && !special && wasValid)
            return;

        if (nv != old || special)
        {
            const bool pending = HasPendingDraw();
            const bool skipEmpty = !pending && emptyFlushSkipOpt;
            if (skipEmpty)
                flushSkips++;
            else
                Flush();
        }

        bp[reg] = nv;
        valid[reg] = 1;
        commits++;

        // OnBP always (A122 does not defer OnBP).
        onBpCalls++;
        if (reg == 0x52 || reg == 0x65 || (reg >= 0xE0 && reg <= 0xE7))
            sideEffects++;
    }
};

static uint32_t BpWord(uint32_t reg, uint32_t val24)
{
    return ((reg & 0xFF) << 24) | (val24 & 0xFFFFFF);
}

int main()
{
    // 1) Empty ordinary BP change: skip Flush, still Commit+OnBP.
    {
        Host h;
        h.ApplyBpWord(BpWord(0x88, 0x111));
        if (h.flushCalls != 0 || h.flushSkips != 1) return Fail("empty ordinary should skip flush");
        if (h.commits != 1 || h.onBpCalls != 1) return Fail("empty ordinary commit/onbp");
        if (h.bp[0x88] != 0x111u) return Fail("ordinary value");
    }

    // 2) Pending geometry: must Flush before Commit (seal under prior BP).
    {
        Host h;
        h.bp[0x88] = 0x100;
        h.valid[0x88] = 1;
        h.QueueDraw(12);
        h.ApplyBpWord(BpWord(0x88, 0x200));
        if (h.flushSkips != 0 || h.nonEmptyFlushes != 1) return Fail("pending must flush");
        if (h.pendingIndices != 0) return Fail("pending drained");
        if (h.bp[0x88] != 0x200u || h.commits != 1) return Fail("pending commit after flush");
    }

    // 3) Opt-off: always Flush even when empty.
    {
        Host h;
        h.emptyFlushSkipOpt = false;
        h.ApplyBpWord(BpWord(0x80, 0x1));
        if (h.flushSkips != 0 || h.emptyFlushes != 1) return Fail("opt-off empty flush");
        if (h.commits != 1 || h.onBpCalls != 1) return Fail("opt-off commit/onbp");
    }

    // 4) Identical ordinary: A5b nop — no Flush accounting.
    {
        Host h;
        h.bp[0x84] = 0x55;
        h.valid[0x84] = 1;
        h.ApplyBpWord(BpWord(0x84, 0x55));
        if (h.flushCalls || h.flushSkips || h.commits || h.onBpCalls)
            return Fail("identical ordinary must full-nop");
    }

    // 5) Special E0–E7 identical still enters Flush gate (not A5b); empty skip applies.
    {
        Host h;
        h.bp[0xE2] = 0xABC;
        h.valid[0xE2] = 1;
        h.ApplyBpWord(BpWord(0xE2, 0xABC));
        if (h.flushSkips != 1 || h.flushCalls != 0) return Fail("special identical empty skip");
        if (h.commits != 1 || h.sideEffects != 1) return Fail("special identical still OnBP");
    }

    // 6) Trigger 0x52 with pending: nonempty Flush before side effect.
    {
        Host h;
        h.QueueDraw(6);
        h.ApplyBpWord(BpWord(0x52, 0x4000));
        if (h.nonEmptyFlushes != 1 || h.flushSkips != 0) return Fail("trigger pending flush");
        if (h.sideEffects != 1 || h.bp[0x52] != 0x4000u) return Fail("trigger side effect");
    }

    // 7) Trigger 0x52 empty: skip Flush; OnBP still runs (DoEFBCopy owns its own Flush).
    {
        Host h;
        h.ApplyBpWord(BpWord(0x52, 0x4000));
        if (h.flushSkips != 1 || h.flushCalls != 0) return Fail("trigger empty skip");
        if (h.sideEffects != 1) return Fail("trigger OnBP required");
    }

    // 8) Ordering: draw → BP change → draw observes new state only after barrier flush.
    {
        Host h;
        h.ApplyBpWord(BpWord(0x41, 0x1)); // establish blend
        h.QueueDraw(3);
        h.ApplyBpWord(BpWord(0x41, 0x2)); // change — must flush pending under old
        if (h.nonEmptyFlushes != 1) return Fail("ordering barrier");
        h.QueueDraw(3);
        h.Flush();
        if (h.nonEmptyFlushes != 2) return Fail("second draw flush");
        if (h.bp[0x41] != 0x2u) return Fail("final blend state");
    }

    std::printf("scr_a122_bp_empty_flush_skip_test OK\n");
    return 0;
}
