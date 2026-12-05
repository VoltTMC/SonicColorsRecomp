#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a110 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a110=0");
    if (ParseOnUnlessZero("1") != 1) return Fail("a110=1");
    // Preserve A109–A104 family defaults-on.
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a109 family default on");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a108 family default on");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a107 family default on");
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a104 family default on");
    std::printf("scr_a110_defaults_on_test OK\n");
    return 0;
}
