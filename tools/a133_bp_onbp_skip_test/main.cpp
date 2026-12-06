// A133: no-op OnBP skip classification (EFB/TLUT/konst remain immediate).
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool NeedsImmediateOnBp(uint32_t reg)
{
    return reg == 0x52 || reg == 0x65 || (reg >= 0xE0 && reg <= 0xE7);
}

static bool SkipNoop(bool opt, uint32_t reg)
{
    return opt && !NeedsImmediateOnBp(reg);
}

int main()
{
    if (!NeedsImmediateOnBp(0x52) || !NeedsImmediateOnBp(0x65)) return Fail("efb/tlut");
    if (!NeedsImmediateOnBp(0xE0) || !NeedsImmediateOnBp(0xE7)) return Fail("konst");
    if (NeedsImmediateOnBp(0x00) || NeedsImmediateOnBp(0x41) || NeedsImmediateOnBp(0xC0))
        return Fail("ordinary");
    if (!SkipNoop(true, 0x41) || SkipNoop(true, 0x52)) return Fail("skip gate");
    if (SkipNoop(false, 0x41)) return Fail("opt off");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default");
    if (ParseOnUnlessZero("0") != 0) return Fail("=0");
    std::printf("scr_a133_bp_onbp_skip_test OK\n");
    return 0;
}
