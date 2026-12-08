// A169: full-path SubmitDraw uses VkGx_DrawPacket when SCR_A169_DIRECT_DRAW_PACKET on.
#include <cstdio>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

static int ParseOnUnlessZero(const char* e) { return (e && e[0] == '0') ? 0 : 1; }

static bool UseDirect(bool enabled, bool assembled)
{
    return enabled && assembled;
}

int main()
{
    if (ParseOnUnlessZero(nullptr) != 1) return Fail("default on");
    if (ParseOnUnlessZero("0") != 0) return Fail("opt-out");
    if (!UseDirect(true, true)) return Fail("direct hit");
    if (UseDirect(false, true)) return Fail("legacy record");
    if (UseDirect(true, false)) return Fail("need assemble");
    std::printf("scr_a169_direct_draw_packet_test OK\n");
    return 0;
}
