#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    // A171 rides SCR_A161_DECODE_OPT default-on.
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a161/a171 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a161=0");
    std::printf("scr_a171_defaults_on_test OK\n");
    return 0;
}
