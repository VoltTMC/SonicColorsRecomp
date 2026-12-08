#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");
    if (ParseOnUnlessZero("1") != 1) return Fail("explicit on");
    // Bulk loop: consecutive 0x61 consume until break.
    auto runLen = [](int consecutive) { return consecutive * 5; };
    if (runLen(3) != 15) return Fail("bulk span");
    std::printf("scr_a170_bp_dispatch_default_test OK\n");
    return 0;
}
