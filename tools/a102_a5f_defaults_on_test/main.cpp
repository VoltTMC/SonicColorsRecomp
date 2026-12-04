// A102: A5f remains opt-in after post-A101 MEASURE (not default-on).
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Mirrors gx_defer.cpp EnvTruthy / opt-in policy.
static int A5fEnabled(const char* envVal)
{
    if (!envVal || !envVal[0]) return 0;
    if (envVal[0] == '0') return 0;
    return 1;
}

int main()
{
    if (A5fEnabled(nullptr) != 0) return Fail("unset => off");
    if (A5fEnabled("") != 0) return Fail("empty => off");
    if (A5fEnabled("0") != 0) return Fail("0 => off");
    if (A5fEnabled("1") != 1) return Fail("1 => on");

    // Contrast: A102 MaterialSnapshot reuse defaults ON.
    auto MatReuse = [](const char* e) { return !(e && e[0] == '0'); };
    if (!MatReuse(nullptr)) return Fail("mat reuse unset => on");
    if (MatReuse("0")) return Fail("mat reuse 0 => off");
    if (!MatReuse("1")) return Fail("mat reuse 1 => on");

    std::printf("scr_a102_a5f_defaults_on_test OK\n");
    return 0;
}
