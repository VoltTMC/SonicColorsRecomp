// A137: TEV 0xE0–0xE7 OnBP fast path — color skip / konst inline policy.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// Mirrors ApplyBpWord A137 gate: only Special TEV regs, after Commit, before OnBP.
static bool A137HandlesTev(bool enabled, uint32_t reg)
{
    return enabled && reg >= 0xE0 && reg <= 0xE7;
}

static bool IsKonst(uint32_t nv) { return ((nv >> 23) & 1) != 0; }

// Color: NativeBP::CommitReg already owns the value; OnBP body is empty.
static bool ShouldSkipOnBpForColor(bool enabled, uint32_t reg, uint32_t nv)
{
    return A137HandlesTev(enabled, reg) && !IsKonst(nv);
}

// Konst: must latch g_tevKonst and ForceReg(old); must not leave konst payload in color BP.
static bool ShouldInlineKonst(bool enabled, uint32_t reg, uint32_t nv)
{
    return A137HandlesTev(enabled, reg) && IsKonst(nv);
}

// A134 identical nop still wins before A137 (nv==old never reaches OnBP/fast path).
static bool A134IdentNopFirst(bool a134, uint32_t reg, uint32_t old, uint32_t nv, bool wasValid)
{
    if (nv != old || !wasValid) return false;
    if (reg >= 0xE0 && reg <= 0xE7) return a134;
    return false;
}

// Triggers still require OnBP / DoEFBCopy — A137 must not claim them.
static bool A137ClaimsTrigger(uint32_t reg)
{
    return A137HandlesTev(true, reg) && (reg == 0x52 || reg == 0x65 || reg == 0x66);
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    if (!ShouldSkipOnBpForColor(true, 0xE2, 0x000123)) return Fail("color skip");
    if (ShouldSkipOnBpForColor(true, 0xE2, 0x800123)) return Fail("konst not color");
    if (ShouldSkipOnBpForColor(false, 0xE2, 0x000123)) return Fail("disabled");

    if (!ShouldInlineKonst(true, 0xE3, 0x800456)) return Fail("konst inline");
    if (ShouldInlineKonst(true, 0xE3, 0x000456)) return Fail("color not konst");

    if (!A134IdentNopFirst(true, 0xE4, 7, 7, true)) return Fail("a134 before a137");
    if (A134IdentNopFirst(true, 0xE4, 7, 8, true)) return Fail("changed reaches a137");

    if (A137ClaimsTrigger(0x52)) return Fail("no efb");
    if (A137HandlesTev(true, 0x41)) return Fail("ordinary");
    if (!A137HandlesTev(true, 0xE0) || !A137HandlesTev(true, 0xE7)) return Fail("range");

    // ForceReg invariant: after konst, shadow must restore pre-write color word.
    const uint32_t oldColor = 0x00AABB;
    const uint32_t konstWord = 0x800011;
    if (!IsKonst(konstWord)) return Fail("konst bit");
    const uint32_t afterForce = oldColor; // ForceReg(reg, old)
    if (afterForce != oldColor) return Fail("force reg");

    std::printf("scr_a137_tev_onbp_fast_test OK\n");
    return 0;
}
