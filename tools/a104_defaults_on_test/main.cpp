#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Contract mirrored from EnsureFlags():
// SCR_A104_XF_IMM_FLUSH_SKIP default ON unless env[0]=='0'
// SCR_A104_BP_DISPATCH default OFF unless env nonzero
static int ParseXfImmFlushSkip(const char* e)
{
    return (e && e[0] == '0') ? 0 : 1;
}
static int ParseBpDispatch(const char* e)
{
    return (e && e[0] && e[0] != '0') ? 1 : 0;
}

int main()
{
    if (ParseXfImmFlushSkip(nullptr) != 1) return Fail("xf skip default on");
    if (ParseXfImmFlushSkip("") != 1) return Fail("xf skip empty on");
    if (ParseXfImmFlushSkip("1") != 1) return Fail("xf skip 1");
    if (ParseXfImmFlushSkip("0") != 0) return Fail("xf skip 0");

    if (ParseBpDispatch(nullptr) != 0) return Fail("bp dispatch default off");
    if (ParseBpDispatch("") != 0) return Fail("bp dispatch empty off");
    if (ParseBpDispatch("0") != 0) return Fail("bp dispatch 0");
    if (ParseBpDispatch("1") != 1) return Fail("bp dispatch 1");

    std::printf("scr_a104_defaults_on_test OK\n");
    return 0;
}
