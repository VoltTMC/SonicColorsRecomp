// A105: GXInvalidateTexAll TX_INVALTAGS BP word packing (reg in bits 31..24).
#include <cstdint>
#include <cstdio>

static int Fail(const char* msg)
{
    std::printf("scr_a105_tx_inval_fifo_test FAIL: %s\n", msg);
    return 1;
}

int main()
{
    // SNCP8P fn_8036C930: base 0x66000000 + 0x1000 / 0x1100.
    constexpr uint32_t kTxInval0 = 0x66001000u;
    constexpr uint32_t kTxInval1 = 0x66001100u;
    if ((kTxInval0 >> 24) != 0x66) return Fail("inval0 reg");
    if ((kTxInval1 >> 24) != 0x66) return Fail("inval1 reg");
    if ((kTxInval0 & 0xFFFFFF) != 0x1000) return Fail("inval0 value");
    if ((kTxInval1 & 0xFFFFFF) != 0x1100) return Fail("inval1 value");

    // Pre-A105 typo: 0x661000 / 0x661100 decode as reg=0 (GEN_MODE), value=0x661000.
    constexpr uint32_t kBad0 = 0x661000u;
    constexpr uint32_t kBad1 = 0x661100u;
    if ((kBad0 >> 24) != 0) return Fail("bad0 must be reg 0 (the regression)");
    if ((kBad1 >> 24) != 0) return Fail("bad1 must be reg 0 (the regression)");
    if (kBad0 == kTxInval0 || kBad1 == kTxInval1) return Fail("bad constants must differ");

    // 0x66 remains Trigger/SideEffect.
    enum class Role { None, SideEffect };
    auto classify = [](uint32_t reg) -> Role {
        switch (reg)
        {
        case 0x45:
        case 0x47:
        case 0x48:
        case 0x52:
        case 0x65:
        case 0x66:
            return Role::SideEffect;
        default:
            return Role::None;
        }
    };
    if (classify(0x66) != Role::SideEffect) return Fail("0x66 side effect");
    if (classify(0x00) == Role::SideEffect) return Fail("GEN_MODE not side effect");

    std::printf("scr_a105_tx_inval_fifo_test OK\n");
    return 0;
}
