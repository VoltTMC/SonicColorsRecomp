#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a139 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a139=0");
    if (ParseOnUnlessZero("1") != 1) return Fail("a139=1");
    std::printf("scr_a139_defaults_on_test OK\n");
    return 0;
}
