// A109: SealXf generation reuse against real NativeRender_SealDrawBatch.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

bool VkGx_IsActive() { return false; }
bool VkGx_DrawPacket(const NativeDrawPacket&, std::string&) { return true; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error)
{
    if (cmd.kind == NativeRender::CmdKind::Draw && cmd.draw)
        return VkGx_DrawPacket(*cmd.draw, error);
    return true;
}
bool VkGx_ExecuteFrame(const NativeRender::Frame&, std::string&) { return true; }
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest&, std::string&) { return true; }

int main()
{
    // Default-on SCR_A109_XF_SEAL_REUSE (no setenv — MinGW lacks POSIX setenv).
    NativeRender_ResetStats();

    float xf[0x680];
    for (uint32_t i = 0; i < 0x680; i++)
        xf[i] = (float)i;

    GfxDrawBatch a{};
    a.xfmem = xf;
    a.xfFloatCount = 0x680;
    a.xfDirty = true;
    a.xfGeneration = 42;
    NativeRender_SealDrawBatch(a);
    Expect(NativeRender_XfIsSealed(a), "first seal");
    Expect(NativeRender_Stats().xfSeals == 1, "first memcpy seal");
    Expect(NativeRender_Stats().xfSealReuse == 0, "no reuse yet");
    const float* snapA = a.xfmem;

    // Same source + generation, fresh batch (Flush rebinds xfmem each time).
    GfxDrawBatch b{};
    b.xfmem = xf;
    b.xfFloatCount = 0x680;
    b.xfDirty = false;
    b.xfGeneration = 42;
    NativeRender_SealDrawBatch(b);
    Expect(NativeRender_XfIsSealed(b), "reuse sealed");
    Expect(NativeRender_Stats().xfSeals == 1, "no second memcpy");
    Expect(NativeRender_Stats().xfSealReuse == 1, "reuse counted");
    Expect(b.xfmem == snapA, "same shared snap");
    Expect(b.xfmem[7] == 7.0f, "reuse points at snap contents");

    // Generation bump forces memcpy even with same source pointer.
    xf[0] = 999.0f;
    GfxDrawBatch c{};
    c.xfmem = xf;
    c.xfFloatCount = 0x680;
    c.xfDirty = true;
    c.xfGeneration = 43;
    NativeRender_SealDrawBatch(c);
    Expect(NativeRender_Stats().xfSeals == 2, "gen bump memcpy");
    Expect(c.xfmem[0] == 999.0f, "new snap contents");
    Expect(NativeRender_Stats().xfSealReuse == 1, "reuse unchanged");
    // Shared snap: earlier sealed pointer now observes S1 (why deferred Execute is unsafe).
    Expect(snapA[0] == 999.0f, "shared snap overwritten — deferral unsafe");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a109_xf_seal_reuse_test OK\n");
    return 0;
}
