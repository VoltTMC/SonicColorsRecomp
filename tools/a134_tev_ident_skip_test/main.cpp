// A134: identical TEV 0xE0–0xE7 may nop; triggers must not.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

enum class Cls { Ordinary, Special, Trigger, Unknown };

static Cls Classify(uint32_t reg)
{
    switch (reg)
    {
    case 0x45:
    case 0x47:
    case 0x48:
    case 0x52:
    case 0x65:
    case 0x66:
        return Cls::Trigger;
    default:
        if (reg >= 0xE0 && reg <= 0xE7) return Cls::Special;
        if (reg > 0xFF) return Cls::Unknown;
        return Cls::Ordinary;
    }
}

static bool IdentNop(bool a134, uint32_t reg, uint32_t old, uint32_t nv, bool wasValid)
{
    if (nv != old || !wasValid) return false;
    const Cls c = Classify(reg);
    if (c == Cls::Ordinary) return true;
    if (a134 && c == Cls::Special) return true;
    return false;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (!IdentNop(true, 0x41, 1, 1, true)) return Fail("ordinary");
    if (!IdentNop(true, 0xE3, 1, 1, true)) return Fail("tev identical");
    if (IdentNop(true, 0xE3, 1, 2, true)) return Fail("tev changed");
    if (IdentNop(false, 0xE3, 1, 1, true)) return Fail("tev opt off");
    if (IdentNop(true, 0x52, 1, 1, true)) return Fail("efb trigger");
    if (IdentNop(true, 0x65, 1, 1, true)) return Fail("tlut trigger");
    if (IdentNop(true, 0x66, 1, 1, true)) return Fail("inval trigger");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default");
    std::printf("scr_a134_tev_ident_skip_test OK\n");
    return 0;
}
