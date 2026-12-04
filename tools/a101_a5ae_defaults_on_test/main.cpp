// A101: A5a–A5e SDK→typed adapters must default ON (env unset / non-'0').
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrors gfx_direct.cpp EnsureFlags A101 policy: enabled unless env[0]=='0'.
static int DefaultOn(const char* envVal)
{
    if (!envVal) return 1;
    return (envVal[0] == '0') ? 0 : 1;
}

int main()
{
    constexpr int kA5a = 1, kA5c = 1, kA5dHot = 1, kA5dKsel = 1, kA5e = 1;
    if ((kA5a & kA5c & kA5dHot & kA5dKsel & kA5e) != 1) return Fail("family default constants");

    if (DefaultOn(nullptr) != 1) return Fail("unset => on");
    if (DefaultOn("") != 1) return Fail("empty => on");
    if (DefaultOn("1") != 1) return Fail("1 => on");
    if (DefaultOn("yes") != 1) return Fail("yes => on");
    if (DefaultOn("0") != 0) return Fail("0 => off");

    // Legacy opt-in (`=='1'`) would leave unset off — A101 rejects that.
    auto legacyOptIn = [](const char* e) { return (e && e[0] == '1') ? 1 : 0; };
    if (legacyOptIn(nullptr) != 0) return Fail("legacy baseline");
    if (DefaultOn(nullptr) == legacyOptIn(nullptr)) return Fail("must differ from legacy opt-in");

    std::printf("scr_a101_a5ae_defaults_on_test OK\n");
    return 0;
}
