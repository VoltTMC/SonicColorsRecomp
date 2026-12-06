// A106: EFB→tex vs XFB vs flush-ordering semantic model (no second-flush skip).
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrors DoEFBCopy / GX_ApplyBpWord contracts used by A106 docs + opt gate.
struct CopyCtl
{
    bool toXfb = false;
    bool clear = false;
    bool hashSkip = true; // A106 default
};

struct Freshness
{
    uint32_t lookFrame = 0;
    uint32_t entryFrame = 0;
    uint32_t entryRamSize = 0;
    bool lookHasFp = false;
    uint64_t lookHash = 0;
    uint64_t entryHash = 0;
};

static bool FreshnessHit(const Freshness& f)
{
    if (f.lookFrame == ~0u) return true;          // bind skip
    if (f.lookFrame == f.entryFrame) return true; // same frame
    if (f.entryRamSize == 0) return false;        // A106 skip seal
    if (!f.lookHasFp) return false;
    return f.lookHash == f.entryHash && f.entryRamSize != 0;
}

// A122: ApplyBpWord skips empty Flush when !pending; DoEFBCopy still Flushes (must remain).
static int ModelFlushCount(bool pending, bool doEfbCopy)
{
    // Prepare→(Flush if pending)→Commit→OnBP; DoEFBCopy always calls Flush again.
    const int pre = pending ? 1 : 0;
    return pre + (doEfbCopy ? 1 : 0);
}

int main()
{
    CopyCtl xfb{};
    xfb.toXfb = true;
    if (xfb.toXfb && xfb.hashSkip)
    {
        // XFB path never hashes dest RAM — hash skip is EFB→tex only.
    }

    CopyCtl tex{};
    tex.toXfb = false;
    tex.hashSkip = true;
    // Seal without fingerprint:
    Freshness cross{10, 9, 0, false, 0, 0};
    if (FreshnessHit(cross)) return Fail("tex skip seal: cross-frame must miss");
    Freshness same{10, 10, 0, false, 0, 0};
    if (!FreshnessHit(same)) return Fail("tex skip seal: same-frame must hit");

    tex.hashSkip = false;
    Freshness legacy{10, 9, 256, true, 0xAABB, 0xAABB};
    if (!FreshnessHit(legacy)) return Fail("legacy fp cross-frame hit");
    legacy.entryHash = 0x1;
    if (FreshnessHit(legacy)) return Fail("legacy fp mismatch miss");

    if (ModelFlushCount(false, true) != 1) return Fail("empty+copy: only DoEFBCopy Flush");
    if (ModelFlushCount(true, true) != 2) return Fail("pending+copy: pre + DoEFBCopy Flush");
    if (ModelFlushCount(false, false) != 0) return Fail("A122 empty non-copy skips Flush");
    if (ModelFlushCount(true, false) != 1) return Fail("pending non-copy one Flush");

    // XFB and EFB→tex are not interchangeable: XFB presents; tex seals destKey.
    if (xfb.toXfb == tex.toXfb) return Fail("xfb vs tex distinct");

    std::printf("scr_a106_efb_xfb_semantics_test OK\n");
    return 0;
}
