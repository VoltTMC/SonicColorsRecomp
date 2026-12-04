// A101: direct BP path must still apply special/trigger regs (no identical-skip).
#include <cstdint>
#include <cstdio>

enum class GxBpClass : uint8_t { Ordinary = 0, Special, Trigger, Unknown };

static GxBpClass Classify(uint32_t reg)
{
    switch (reg)
    {
    case 0x45:
    case 0x47:
    case 0x48:
        return GxBpClass::Trigger;
    case 0x52: // EFB copy
    case 0x65: // TLUT
    case 0x66: // TX_INVALTAGS
        return GxBpClass::Trigger;
    default:
        if (reg >= 0xE0 && reg <= 0xE7) return GxBpClass::Special;
        if (reg > 0xFF) return GxBpClass::Unknown;
        return GxBpClass::Ordinary;
    }
}

static bool CanSkipIdentical(uint32_t reg, uint32_t oldv, uint32_t nv, bool shadowValid)
{
    const GxBpClass c = Classify(reg);
    if (c != GxBpClass::Ordinary) return false;
    return nv == oldv && shadowValid;
}

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main()
{
    // Ordinary identical → skip (FIFO bpNop / direct hot flush-skip family).
    if (!CanSkipIdentical(0x41, 0x123, 0x123, true)) return Fail("ordinary skip");
    if (CanSkipIdentical(0x41, 0x123, 0x124, true)) return Fail("ordinary change");
    if (CanSkipIdentical(0x41, 0x123, 0x123, false)) return Fail("invalid shadow");

    // Triggers / specials never skip — EFB copy, PE finish, etc.
    if (CanSkipIdentical(0x52, 1, 1, true)) return Fail("efb copy");
    if (CanSkipIdentical(0x45, 0, 0, true)) return Fail("pe finish");
    if (CanSkipIdentical(0xE0, 0, 0, true)) return Fail("tev special");

    // A5d TX_INVAL 0x66 is trigger-class → must execute.
    if (CanSkipIdentical(0x66, 0, 0, true)) return Fail("tx inval");

    std::printf("scr_a101_direct_bp_side_effect_policy_test OK\n");
    return 0;
}
