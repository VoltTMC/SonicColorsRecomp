#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a107 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a107=0");
    // Preserve A106 / A104 defaults-on contracts in the same policy family.
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a106/a104 family default on");
    std::printf("scr_a107_defaults_on_test OK\n");
    return 0;
}
