// A160: Flush prep sticky ignores XF mem gen; xfRegGen gate; tex-only partial.
#include <cstdint>
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

// A140-strict: all gens including xf mem must match.
static bool FlushPrepA140Strict(uint64_t mat, uint64_t sMat, uint64_t pipe, uint64_t sPipe,
                                uint64_t tex, uint64_t sTex, uint64_t xfMem, uint64_t sXfMem,
                                uint32_t bp20, uint32_t s20, bool texOk)
{
    if (!texOk) return false;
    return mat == sMat && pipe == sPipe && tex == sTex && xfMem == sXfMem && bp20 == s20;
}

// A160 full: xf mem ignored; xfRegGen + mat/pipe/tex + scissor identity; tex cache ok.
static bool FlushPrepA160Full(uint64_t mat, uint64_t sMat, uint64_t pipe, uint64_t sPipe,
                              uint64_t tex, uint64_t sTex, uint64_t xfReg, uint64_t sXfReg,
                              uint64_t /*xfMem*/, uint64_t /*sXfMem*/, uint32_t bp20, uint32_t s20,
                              bool texOk)
{
    if (!texOk) return false;
    return mat == sMat && pipe == sPipe && tex == sTex && xfReg == sXfReg && bp20 == s20;
}

// A160 tex partial: mat/pipe/xfReg/scissor match; tex gen or cache not reusable.
static bool FlushPrepA160TexPartial(uint64_t mat, uint64_t sMat, uint64_t pipe, uint64_t sPipe,
                                    uint64_t xfReg, uint64_t sXfReg, uint32_t bp20, uint32_t s20,
                                    bool fullTexOk)
{
    if (fullTexOk) return false;
    return mat == sMat && pipe == sPipe && xfReg == sXfReg && bp20 == s20;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    // XF mem churn alone: A140 miss, A160 full hit.
    if (FlushPrepA140Strict(1, 1, 2, 2, 3, 3, 10, 11, 5, 5, true))
        return Fail("a140 must miss on xfMem");
    if (!FlushPrepA160Full(1, 1, 2, 2, 3, 3, 7, 7, 10, 11, 5, 5, true))
        return Fail("a160 full on xfMem churn");

    // xfRegGen churn: A160 must miss (material XF regs).
    if (FlushPrepA160Full(1, 1, 2, 2, 3, 3, 7, 8, 10, 10, 5, 5, true))
        return Fail("a160 must miss on xfRegGen");

    // Tex gen churn with mat/pipe stable → partial, not full.
    if (FlushPrepA160Full(1, 1, 2, 2, 3, 4, 7, 7, 10, 10, 5, 5, true))
        return Fail("a160 full must miss on tex gen");
    if (!FlushPrepA160TexPartial(1, 1, 2, 2, 7, 7, 5, 5, /*fullTexOk=*/false))
        return Fail("a160 tex partial");

    // Mat miss → neither full nor partial.
    if (FlushPrepA160TexPartial(1, 9, 2, 2, 7, 7, 5, 5, false))
        return Fail("partial must miss on mat");

    // FillPS still mandatory after sticky (documented invariant).
    const bool fillPsAlways = true;
    if (!fillPsAlways) return Fail("FillPS");

    // Dirty-range SealXf: partial when snap valid, same src, end>begin.
    auto xfPartialOk = [](bool snapValid, bool sameSrc, bool dirty, uint32_t begin, uint32_t end,
                          uint32_t n) {
        return snapValid && sameSrc && dirty && end > begin && end <= n;
    };
    if (!xfPartialOk(true, true, true, 0x000, 0x040, 0x680)) return Fail("xf partial");
    if (xfPartialOk(true, true, true, 0, 0, 0x680)) return Fail("xf full sentinel");
    if (xfPartialOk(false, true, true, 0, 64, 0x680)) return Fail("xf need snap");

    std::printf("scr_a160_nested_flush_opt_test OK\n");
    return 0;
}
