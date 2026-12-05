#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

// Contracts mirrored from production EnsureFlags / EfbDestHashSkipEnabled:
// SCR_A106_EFB_DEST_HASH_SKIP default ON unless env[0]=='0'
// SCR_A104_XF_IMM_FLUSH_SKIP default ON unless env[0]=='0'
// SCR_A105 TX_INVAL packing is separate (HOT); A106 must not change that default.
static int ParseA106Skip(const char* e) { return (e && e[0] == '0') ? 0 : 1; }
static int ParseA104XfSkip(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

int main()
{
    if (ParseA106Skip(nullptr) != 1) return Fail("a106 skip default on");
    if (ParseA106Skip("0") != 0) return Fail("a106 skip off");
    if (ParseA106Skip("1") != 1) return Fail("a106 skip on");

    if (ParseA104XfSkip(nullptr) != 1) return Fail("a104 xf skip still default on");
    if (ParseA104XfSkip("0") != 0) return Fail("a104 xf skip off");

    std::printf("scr_a106_defaults_on_test OK\n");
    return 0;
}
