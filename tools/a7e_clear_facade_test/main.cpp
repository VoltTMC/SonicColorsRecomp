// A7e: clear facade seal + mutation isolation (no GPU).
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
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
static int g_clearCalls = 0;
static NativeClearRequest g_clearSeen{};
bool VkGx_ClearEfb(int x0, int y0, int x1, int y1, float r, float g, float b, float a, float depth,
                   bool clearColor, bool clearDepth, std::string&)
{
    g_clearCalls++;
    g_clearSeen.x0 = x0;
    g_clearSeen.y0 = y0;
    g_clearSeen.x1 = x1;
    g_clearSeen.y1 = y1;
    g_clearSeen.color[0] = r;
    g_clearSeen.color[1] = g;
    g_clearSeen.color[2] = b;
    g_clearSeen.color[3] = a;
    g_clearSeen.depth = depth;
    g_clearSeen.clearColor = clearColor;
    g_clearSeen.clearDepth = clearDepth;
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest&, std::string&) { return true; }

bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error)
{
    if (cmd.kind == NativeRender::CmdKind::Draw && cmd.draw)
        return VkGx_DrawPacket(*cmd.draw, error);
    if (cmd.kind == NativeRender::CmdKind::Clear)
    {
        if (!cmd.clear.clearColor && !cmd.clear.clearDepth) return true;
        return VkGx_ClearEfb(cmd.clear.x0, cmd.clear.y0, cmd.clear.x1, cmd.clear.y1,
                             cmd.clear.color[0], cmd.clear.color[1], cmd.clear.color[2],
                             cmd.clear.color[3], cmd.clear.depth, cmd.clear.clearColor,
                             cmd.clear.clearDepth, error);
    }
    if (cmd.kind == NativeRender::CmdKind::EfbCopy)
    {
        GfxEfbCopyRequest gx{};
        gx.sx = cmd.efb.sx; gx.sy = cmd.efb.sy; gx.sw = cmd.efb.sw; gx.sh = cmd.efb.sh;
        gx.destAddr = cmd.efb.destKey; gx.fmt = cmd.efb.fmt; gx.intensity = cmd.efb.intensity;
        gx.depthSrc = cmd.efb.depthSrc; gx.half = cmd.efb.half; gx.gxFrame = cmd.efb.gxFrame;
        gx.ramHash = cmd.efb.ramHash; gx.ramSize = cmd.efb.ramSize;
        gx.hasRamFingerprint = cmd.efb.hasRamFingerprint;
        return VkGx_CopyEfbToTexture(gx, error);
    }
    if (cmd.kind == NativeRender::CmdKind::XfbPresent)
        return VkGx_PresentXfb(cmd.xfb.sx, cmd.xfb.sy, cmd.xfb.sw, cmd.xfb.sh, error);
    return true;
}
bool VkGx_ExecuteFrame(const NativeRender::Frame&, std::string&) { return true; }

int main()
{
    NativeRender_ResetStats();

    // 1/2/3: sealed params immutable after source mutation; color/depth/masks/rect
    NativeClearRequest src{};
    src.x0 = 10;
    src.y0 = 20;
    src.x1 = 100;
    src.y1 = 80;
    src.color[0] = 0.25f;
    src.color[1] = 0.5f;
    src.color[2] = 0.75f;
    src.color[3] = 1.0f;
    src.depth = 0.125f;
    src.clearColor = true;
    src.clearDepth = true;

    NativeClearRequest sealed{};
    Expect(NativeRender_SealClear(src, sealed), "seal clear");
    src.x0 = 999;
    src.color[0] = 1.0f;
    src.depth = 1.0f;
    src.clearDepth = false;
    Expect(sealed.x0 == 10 && sealed.y0 == 20 && sealed.x1 == 100 && sealed.y1 == 80, "rect sealed");
    Expect(sealed.color[0] == 0.25f && sealed.color[1] == 0.5f && sealed.color[2] == 0.75f &&
               sealed.color[3] == 1.0f,
           "color sealed");
    Expect(sealed.depth == 0.125f && sealed.clearColor && sealed.clearDepth, "depth/mask sealed");
    Expect(NativeRender_LastClear().x0 == 10 && NativeRender_LastClear().depth == 0.125f,
           "last clear");

    // 4: ordering — clear then "draw" seal leave last-clear intact
    float xf[4] = {1, 2, 3, 4};
    GfxDrawBatch b{};
    b.xfmem = xf;
    b.xfFloatCount = 4;
    b.xfDirty = true;
    Expect(NativeRender_SealDrawBatch(b), "draw after clear");
    Expect(NativeRender_LastClear().x0 == 10, "clear order preserved vs draw");

    // 5: invalid fails safely
    NativeClearRequest bad = sealed;
    bad.x1 = bad.x0 - 1;
    NativeClearRequest out{};
    Expect(!NativeRender_SealClear(bad, out), "inverted rect fails");
    Expect(NativeRender_Stats().clearFails >= 1, "fail counted");

    bad = sealed;
    bad.depth = 2.0f;
    Expect(!NativeRender_SealClear(bad, out), "bad depth fails");

    // Execute path with inactive backend still seals + execs
    std::string err;
    NativeClearRequest exec = sealed;
    Expect(NativeRender_Clear(exec, err), "clear exec inactive");
    Expect(NativeRender_Stats().clearExecs >= 1, "clear exec counted");
    // VkGx inactive → ClearEfb not called
    Expect(g_clearCalls == 0, "no VkGx clear when inactive");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7e_clear_facade_test OK\n");
    return 0;
}
