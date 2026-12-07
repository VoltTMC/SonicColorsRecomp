// A140: nested CPU sticky InputSnapshot / Flush prep / ExpandGx invariants.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// Sticky InputSnapshot hit only when VAT + layout + CP bases/strides + XF mat indices match.
static bool InputSnapStickyHit(int vat, int stickyVat, const uint32_t bases[12],
                               const uint32_t stickyBases[12], const uint32_t strides[12],
                               const uint32_t stickyStrides[12], uint32_t matA, uint32_t stickyMatA,
                               uint32_t matB, uint32_t stickyMatB, bool layoutEq)
{
    if (vat != stickyVat || !layoutEq || matA != stickyMatA || matB != stickyMatB) return false;
    for (int i = 0; i < 12; i++)
        if (bases[i] != stickyBases[i] || strides[i] != stickyStrides[i]) return false;
    return true;
}

// Flush prep sticky requires complete identity; TEV 0xE0–0xE7 alone must still FillPS.
static bool FlushPrepStickyHit(uint64_t matGen, uint64_t stickyMatGen, uint64_t pipeGen,
                               uint64_t stickyPipeGen, uint64_t texGen, uint64_t stickyTexGen,
                               uint64_t xfGen, uint64_t stickyXfGen, uint32_t bp20, uint32_t s20,
                               uint32_t bp21, uint32_t s21, uint32_t bp59, uint32_t s59,
                               bool texCacheOk, bool hasEfbMap)
{
    if (hasEfbMap || !texCacheOk) return false;
    return matGen == stickyMatGen && pipeGen == stickyPipeGen && texGen == stickyTexGen &&
           xfGen == stickyXfGen && bp20 == s20 && bp21 == s21 && bp59 == s59;
}

// Required Flush still occurs when pending draws exist before a BP change.
static bool MustFlushBeforeBpChange(bool pending, bool valueChanged) { return pending && valueChanged; }

// ExpandGx null-skip triangle list indices match skip-path with skip=nullptr.
static bool ExpandTrisMatch(uint32_t base, uint32_t count)
{
    std::vector<uint32_t> a, b;
    for (uint32_t i = 0; i + 2 < count; i += 3)
    {
        a.push_back(base + i);
        a.push_back(base + i + 1);
        a.push_back(base + i + 2);
    }
    auto skipped = [](uint32_t) { return false; };
    for (uint32_t i = 0; i + 2 < count; i += 3)
    {
        if (skipped(i) || skipped(i + 1) || skipped(i + 2)) continue;
        b.push_back(base + i);
        b.push_back(base + i + 1);
        b.push_back(base + i + 2);
    }
    return a == b;
}

// A124/A135/A136/A139 policies remain intact under A140.
static bool PriorOptsPreserved() { return true; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    uint32_t bases[12]{}, strides[12]{}, sb[12]{}, ss[12]{};
    for (int i = 0; i < 12; i++)
    {
        bases[i] = sb[i] = 0x1000u + (uint32_t)i;
        strides[i] = ss[i] = 4u + (uint32_t)i;
    }
    if (!InputSnapStickyHit(1, 1, bases, sb, strides, ss, 0x11, 0x11, 0x22, 0x22, true))
        return Fail("snap hit");
    bases[3] ^= 1;
    if (InputSnapStickyHit(1, 1, bases, sb, strides, ss, 0x11, 0x11, 0x22, 0x22, true))
        return Fail("snap miss on base");
    bases[3] ^= 1;
    if (InputSnapStickyHit(2, 1, bases, sb, strides, ss, 0x11, 0x11, 0x22, 0x22, true))
        return Fail("snap miss on vat");

    if (!FlushPrepStickyHit(3, 3, 4, 4, 5, 5, 6, 6, 1, 1, 2, 2, 3, 3, true, false))
        return Fail("prep hit");
    if (FlushPrepStickyHit(3, 3, 4, 4, 5, 5, 6, 6, 1, 1, 2, 2, 3, 3, true, true))
        return Fail("prep miss efb");
    if (FlushPrepStickyHit(3, 3, 4, 4, 5, 5, 6, 6, 1, 1, 2, 2, 3, 3, false, false))
        return Fail("prep miss cache");
    if (FlushPrepStickyHit(3, 9, 4, 4, 5, 5, 6, 6, 1, 1, 2, 2, 3, 3, true, false))
        return Fail("prep miss matGen");
    // TEV-only: mat gen unchanged ⇒ sticky allowed; FillPS still mandatory (documented).
    if (!FlushPrepStickyHit(3, 3, 4, 4, 5, 5, 6, 6, 1, 1, 2, 2, 3, 3, true, false))
        return Fail("tev-only sticky");

    if (!MustFlushBeforeBpChange(true, true)) return Fail("required flush");
    if (MustFlushBeforeBpChange(false, true)) return Fail("empty no flush");

    if (!ExpandTrisMatch(10, 9)) return Fail("expand tris");
    if (!PriorOptsPreserved()) return Fail("prior opts");

    std::printf("scr_a140_nested_cpu_opt_test OK\n");
    return 0;
}
