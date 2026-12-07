// A146: executed NativeRender commands release their slot. The XFB frame stays open.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"

#include <cstdio>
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

static bool g_active = false;
static bool g_execFail = false;

bool VkGx_IsActive() { return g_active; }
bool VkGx_DrawPacket(const NativeDrawPacket&, std::string&) { return true; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand&, std::string& error)
{
    if (g_execFail)
    {
        error = "exec fail";
        return false;
    }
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

static bool RecordClear()
{
    NativeClearRequest in{};
    in.x1 = 4;
    in.y1 = 4;
    in.clearColor = true;
    NativeClearRequest sealed{};
    if (!NativeRender_SealClear(in, sealed)) return false;
    NativeRender::FrameCommand cmd{};
    return NativeRender::RecordClear(sealed, cmd);
}

int main()
{
    NativeRender::ResetFrameStats();
    Expect(NativeRender::BeginFrame(1), "begin");

    Expect(RecordClear(), "c0");
    Expect(RecordClear(), "c1");
    Expect(RecordClear(), "c2");
    Expect(NativeRender::CurrentFrame().cmdCount() == 3, "three stored");
    Expect(NativeRender::CurrentFrame().clearCount == 3, "three counted");
    const uint32_t mid = NativeRender::CurrentFrame().cmds[1].ordinal;
    Expect(!NativeRender::ReleaseExecutedCommand(mid), "cannot release a non-tail");
    Expect(NativeRender::CurrentFrame().cmdCount() == 3, "order kept");
    const uint32_t tail = NativeRender::CurrentFrame().cmds.back().ordinal;
    Expect(NativeRender::ReleaseExecutedCommand(tail), "release tail");
    Expect(NativeRender::CurrentFrame().cmdCount() == 2, "tail dropped");
    Expect(NativeRender::CurrentFrame().cmds[0].kind == NativeRender::CmdKind::Clear, "first remains");
    Expect(NativeRender::CurrentFrame().cmds[1].ordinal == mid, "second remains");
    Expect(NativeRender::CurrentFrame().clearCount == 3, "count survives release");

    NativeRender::CancelFrame();

    g_active = true;
    Expect(NativeRender::BeginFrame(2), "begin live");
    std::string err;
    for (int i = 0; i < 4000; i++)
    {
        NativeClearRequest in{};
        in.x1 = 2;
        in.y1 = 2;
        in.clearColor = true;
        if (!NativeRender_Clear(in, err))
        {
            Expect(false, "live clear");
            break;
        }
    }
    Expect(NativeRender::CurrentFrame().cmdCount() == 0, "executed slots released");
    Expect(NativeRender::CurrentFrame().clearCount == 4000, "all clears counted");
    Expect(NativeRender::GetFrameStats().overflowFails == 0, "no overflow");
    Expect(NativeRender::FrameIsOpen(), "frame still open");

    g_execFail = true;
    NativeClearRequest bad{};
    bad.x1 = 2;
    bad.y1 = 2;
    bad.clearColor = true;
    const uint32_t clearsBeforeFail = NativeRender::CurrentFrame().clearCount;
    Expect(!NativeRender_Clear(bad, err), "exec failure");
    Expect(NativeRender::CurrentFrame().cmdCount() == 0, "failed attempt does not keep the slot");
    Expect(NativeRender::CurrentFrame().clearCount == clearsBeforeFail + 1, "failure still counted");
    g_execFail = false;
    Expect(NativeRender_Clear(bad, err), "clear after failure");
    Expect(NativeRender::CurrentFrame().cmdCount() == 0, "recovered slot");

    NativeXfbPresentRequest xfb{};
    xfb.sw = 16;
    xfb.sh = 16;
    Expect(NativeRender_PresentXfb(xfb, err), "present");
    Expect(!NativeRender::FrameIsOpen(), "xfb closed the frame");
    Expect(NativeRender::LastSealedFrame().clearCount == 4002, "sealed counts");
    Expect(NativeRender::LastSealedFrame().cmds.empty(), "sealed storage dropped");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a146_native_frame_capacity_test OK\n");
    return 0;
}
