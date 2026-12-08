// A161: PackedSink memset skip + specialised POS+NRM+TEX0 layout matcher.
#include <cstdint>
#include <cstdio>
#include <cstring>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool TypeOk(uint8_t t) { return t >= 1 && t <= 3; }

static bool MatchSimple(uint8_t pos, uint8_t posCnt, uint8_t posFmt, uint8_t nrm, uint8_t nrmCnt,
                        uint8_t nrmFmt, uint8_t tex0, uint8_t texCnt0, uint8_t texFmt0, uint8_t tex1,
                        uint8_t texMtx0)
{
    if (!TypeOk(pos) || !posCnt || posFmt > 4) return false;
    if (nrm && (!TypeOk(nrm) || nrmCnt || nrmFmt > 4)) return false;
    if (tex0 && (!TypeOk(tex0) || !texCnt0 || texFmt0 > 4)) return false;
    // A171: multi-UV allowed; texMtx still rejected.
    if (texMtx0) return false;
    (void)tex1;
    return true;
}

// GeomAppend resize zeroes once; A161 skips a second per-vert memset.
static bool SkipVertMemset(bool a161, bool bufferAlreadyZero) { return a161 && bufferAlreadyZero; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");

    if (!MatchSimple(3, 1, 4, 3, 0, 4, 3, 1, 4, 0, 0)) return Fail("float idx16");
    if (!MatchSimple(2, 1, 3, 2, 0, 3, 2, 1, 3, 0, 0)) return Fail("s16 idx8");
    if (!MatchSimple(3, 1, 4, 0, 0, 0, 3, 1, 4, 0, 0)) return Fail("pos+tex no nrm");
    if (!MatchSimple(1, 1, 4, 1, 0, 4, 1, 1, 4, 0, 0)) return Fail("direct attrs");
    if (MatchSimple(3, 1, 4, 3, 1, 4, 3, 1, 4, 0, 0)) return Fail("reject NBT");
    if (!MatchSimple(3, 1, 4, 3, 0, 4, 3, 1, 4, 1, 0)) return Fail("allow tex1 A171");
    if (MatchSimple(3, 1, 4, 3, 0, 4, 3, 1, 4, 0, 1)) return Fail("reject texMtx");

    if (!SkipVertMemset(true, true)) return Fail("skip memset");
    if (SkipVertMemset(false, true)) return Fail("legacy memset");
    if (SkipVertMemset(true, false)) return Fail("need zeroed buffer");

    std::printf("scr_a161_decode_opt_test OK\n");
    return 0;
}
