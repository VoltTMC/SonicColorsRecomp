#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a108 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a108=0");
    // Preserve A107/A106/A104 family defaults-on.
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a107 family default on");
    std::printf("scr_a108_defaults_on_test OK\n");
    return 0;
}
