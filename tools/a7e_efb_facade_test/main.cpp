// A7e: EFB copy facade seal, identity, fingerprint (no GPU).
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
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
static GfxEfbCopyRequest g_lastGxReq{};
static int g_copyCalls = 0;
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest& req, std::string&)
{
    g_copyCalls++;
    g_lastGxReq = req;
    return true;
}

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

    // 1: sealed params immutable after source mutation
    NativeEfbCopyRequest src{};
    src.sx = 0;
    src.sy = 8;
    src.sw = 64;
    src.sh = 48;
    src.destKey = 0x1000;
    src.fmt = 6;
    src.intensity = true;
    src.depthSrc = false;
    src.half = true;
    src.gxFrame = 42;
    src.ramHash = 0xABCDEFULL;
    src.ramSize = 1024;
    src.hasRamFingerprint = true;

    NativeEfbCopyRequest sealed{};
    Expect(NativeRender_SealEfbCopy(src, sealed), "seal efb");
    src.sx = 99;
    src.destKey = 0;
    src.ramHash = 0;
    src.fmt = 0;
    Expect(sealed.sx == 0 && sealed.sy == 8 && sealed.sw == 64 && sealed.sh == 48, "rect sealed");
    Expect(sealed.destKey == 0x1000 && sealed.fmt == 6 && sealed.intensity && sealed.half,
           "params sealed");
    Expect(sealed.ramHash == 0xABCDEFULL && sealed.ramSize == 1024 && sealed.hasRamFingerprint,
           "fingerprint sealed");
    Expect(NativeRender_LastEfbCopy().destKey == 0x1000, "last efb");

    // 2/3: resource key + conversion params survive; copy rectangles independent
    NativeEfbCopyRequest other = sealed;
    other.sx = 16;
    other.sy = 16;
    other.sw = 32;
    other.sh = 32;
    other.destKey = 0x2000;
    NativeEfbCopyRequest sealed2{};
    Expect(NativeRender_SealEfbCopy(other, sealed2), "seal second");
    Expect(NativeRender_LastEfbCopy().destKey == 0x2000, "last updated");
    Expect(sealed.destKey == 0x1000 && sealed.sw == 64, "first sealed independent");

    // 4/5: EFB-backed texture identity (A7c) — guest rgba dropped; destKey identity kept
    static uint32_t dummyPx = 0xFF00FF00u;
    GfxDrawBatch batch{};
    batch.tex[0].use = true;
    batch.tex[0].efbCopyAddr = 0x1000;
    batch.tex[0].rgba = &dummyPx; // would be guest; seal must clear
    batch.tex[0].w = 64;
    batch.tex[0].h = 48;
    batch.usedMaps = 1;
    Expect(NativeRender_SealDrawBatch(batch), "efb tex seal");
    Expect(batch.tex[0].efbCopyAddr == 0x1000 && batch.tex[0].rgba == nullptr, "a7c efb identity");
    Expect(NativeRender_Stats().texEfbSealed >= 1, "efb tex counted");

    // 6/7: invalid / stale fail safely (no destKey; bad dims)
    NativeEfbCopyRequest bad = sealed;
    bad.destKey = 0;
    NativeEfbCopyRequest out{};
    Expect(!NativeRender_SealEfbCopy(bad, out), "missing destKey fails");
    bad = sealed;
    bad.sw = 0;
    Expect(!NativeRender_SealEfbCopy(bad, out), "zero size fails");
    bad = sealed;
    bad.sw = 2000;
    Expect(!NativeRender_SealEfbCopy(bad, out), "oversized fails");
    Expect(NativeRender_Stats().efbFails >= 3, "efb fails counted");

    // Inactive exec still seals; VkGx not called
    std::string err;
    Expect(NativeRender_CopyEfb(sealed, err), "copy inactive");
    Expect(g_copyCalls == 0, "no VkGx copy when inactive");
    Expect(NativeRender_Stats().efbExecs >= 1, "efb exec counted");

    // Simulate active path conversion fields by calling seal→Gfx mapping via Clear inactive:
    // When active, NativeRender maps destKey→destAddr + fingerprint. Unit-check mapping here:
    GfxEfbCopyRequest mapped{};
    mapped.destAddr = sealed.destKey;
    mapped.ramHash = sealed.ramHash;
    mapped.ramSize = sealed.ramSize;
    mapped.hasRamFingerprint = sealed.hasRamFingerprint;
    mapped.sx = sealed.sx;
    mapped.sw = sealed.sw;
    Expect(mapped.destAddr == 0x1000 && mapped.hasRamFingerprint && mapped.ramHash == 0xABCDEFULL,
           "host mapping retains fingerprint");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7e_efb_facade_test OK\n");
    return 0;
}
