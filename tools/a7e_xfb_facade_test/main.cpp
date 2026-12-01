// A7e: XFB present facade — EFB region seal; no guest VA (no GPU).
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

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
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
static int g_presentCalls = 0;
static NativeXfbPresentRequest g_presentSeen{};
bool VkGx_PresentXfb(int sx, int sy, int sw, int sh, std::string&)
{
    g_presentCalls++;
    g_presentSeen.sx = sx;
    g_presentSeen.sy = sy;
    g_presentSeen.sw = sw;
    g_presentSeen.sh = sh;
    return true;
}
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

    // Host-owned present params: XFB path blits EFB, not guest RAM. Capture a
    // "guest framebuffer" byte buffer to prove mutation after seal cannot affect
    // the sealed present request (and would not reach Vulkan as a VA).
    std::vector<uint8_t> guestXfb(640 * 480 * 2, 0xAB);
    NativeXfbPresentRequest src{};
    src.sx = 0;
    src.sy = 0;
    src.sw = 640;
    src.sh = 448;

    NativeXfbPresentRequest sealed{};
    Expect(NativeRender_SealXfbPresent(src, sealed), "seal xfb");
    // 1/2: mutate guest bytes + source request
    std::memset(guestXfb.data(), 0xFF, guestXfb.size());
    src.sw = 1;
    src.sh = 1;
    src.sx = 50;
    Expect(sealed.sx == 0 && sealed.sy == 0 && sealed.sw == 640 && sealed.sh == 448,
           "xfb rect sealed");
    Expect(NativeRender_LastXfbPresent().sw == 640 && NativeRender_LastXfbPresent().sh == 448,
           "last xfb");
    // Guest buffer reusable after capture — sealed request independent of guestXfb.
    Expect(guestXfb[0] == 0xFF, "guest reuse after seal");

    // 3: width/height preserved; cropping via sx/sy
    NativeXfbPresentRequest crop = sealed;
    crop.sx = 16;
    crop.sy = 8;
    crop.sw = 608;
    crop.sh = 432;
    NativeXfbPresentRequest sealedCrop{};
    Expect(NativeRender_SealXfbPresent(crop, sealedCrop), "seal crop");
    Expect(sealedCrop.sx == 16 && sealedCrop.sy == 8 && sealedCrop.sw == 608 && sealedCrop.sh == 432,
           "crop sealed");

    // 4: invalid fails safely
    NativeXfbPresentRequest bad = sealed;
    bad.sw = 0;
    NativeXfbPresentRequest out{};
    Expect(!NativeRender_SealXfbPresent(bad, out), "zero size fails");
    bad = sealed;
    bad.sx = -1;
    Expect(!NativeRender_SealXfbPresent(bad, out), "neg origin fails");
    bad = sealed;
    bad.sh = 2000;
    Expect(!NativeRender_SealXfbPresent(bad, out), "oversized fails");
    Expect(NativeRender_Stats().xfbFails >= 3, "xfb fails");

    // 5: ordering — clear then present leaves both last-* correct
    NativeClearRequest cl{};
    cl.x0 = 0;
    cl.y0 = 0;
    cl.x1 = 10;
    cl.y1 = 10;
    cl.clearColor = true;
    NativeClearRequest clOut{};
    Expect(NativeRender_SealClear(cl, clOut), "clear before present");
    Expect(NativeRender_SealXfbPresent(sealed, out), "present after clear");
    Expect(NativeRender_LastClear().x1 == 10 && NativeRender_LastXfbPresent().sw == 640,
           "ordering last-*");

    // 6: VI pacing is not owned by NativeRender — facade only seals/executes present.
    // Inactive exec increments xfbExecs without calling VkGx.
    std::string err;
    Expect(NativeRender_PresentXfb(sealed, err), "present inactive");
    Expect(g_presentCalls == 0, "no VkGx present when inactive");
    Expect(NativeRender_Stats().xfbExecs >= 1, "xfb exec");

    // 7: swapchain recreation is VkGx-owned; facade holds no swapchain handles.
    Expect(sizeof(NativeXfbPresentRequest) < 64, "no vk handles in present request");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7e_xfb_facade_test OK\n");
    return 0;
}
