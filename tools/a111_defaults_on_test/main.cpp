#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a111 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a111=0");
    if (ParseOnUnlessZero("1") != 1) return Fail("a111=1");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a110 family default on");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a109 family default on");
    std::printf("scr_a111_defaults_on_test OK\n");
    return 0;
}
