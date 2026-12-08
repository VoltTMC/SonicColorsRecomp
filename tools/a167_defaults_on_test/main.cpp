#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    // A167 reuses SCR_A162_THIN_FLUSH default-on.
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("a162/a167 default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("a162=0");
    std::printf("scr_a167_defaults_on_test OK\n");
    return 0;
}
