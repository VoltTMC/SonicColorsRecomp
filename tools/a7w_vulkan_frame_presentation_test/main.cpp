// A7w: Record→Execute frame ordering through clear / draw / XFB present (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_render_target.h"
#include "../../runtime/render/native_resource_lifetime.h"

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

static std::vector<NativeRender::CmdKind> g_execOrder;

bool VkGx_IsActive() { return true; }
bool VkGx_DrawPacket(const NativeDrawPacket&, std::string&) { return true; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string&)
{
    g_execOrder.push_back(cmd.kind);
    return true;
}
bool VkGx_ExecuteFrame(const NativeRender::Frame& frame, std::string& error)
{
    g_execOrder.clear();
    for (uint32_t i = 0; i < frame.cmdCount(); i++)
    {
        if (!VkGx_ExecuteFrameCommand(frame.cmds[i], error)) return false;
    }
    return true;
}
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest&, std::string&) { return true; }

static HostVertex MakeVert(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    return v;
}

static GfxDrawBatch MakeBatch()
{
    static HostVertex v[3] = {MakeVert(1), MakeVert(2), MakeVert(3)};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.hasShaderKeys = true;
    std::memset(&b.vsKey, 0, sizeof(b.vsKey));
    std::memset(&b.psKey, 0, sizeof(b.psKey));
    b.vsKey.components = 1;
    b.vsKey.numTexGens = 1;
    b.psKey.numTevStages = 1;
    b.psKey.numTexGens = 1;
    b.psKey.tevOrder[0] = (1u << 6);
    b.psKey.colorComb[0] = 0x123456;
    b.vs.proj[0][0] = 1.f;
    return b;
}

int main()
{
    NativeRenderTarget::ResetStats();
    NativeLifetime::ResetStats();
    NativeRender_ResetStats();

    NativeRenderTarget::PublishPrimary(640, 528, 1);
    Expect(NativeRender::BeginFrame(42), "begin");

    NativeClearRequest cin{};
    cin.x1 = 640;
    cin.y1 = 528;
    cin.clearColor = true;
    cin.clearDepth = true;
    NativeClearRequest clear{};
    Expect(NativeRender_SealClear(cin, clear), "seal clear");

    auto batch = MakeBatch();
    Expect(NativeRender_SealDrawBatch(batch), "seal batch");
    NativeDrawPacket pkt{};
    Expect(NativeRender_AssembleDrawPacket(batch, pkt), "assemble");

    NativeXfbPresentRequest xfbIn{};
    xfbIn.sx = 0;
    xfbIn.sy = 0;
    xfbIn.sw = 640;
    xfbIn.sh = 480;
    NativeXfbPresentRequest xfb{};
    Expect(NativeRender_SealXfbPresent(xfbIn, xfb), "seal xfb");

    NativeRender::FrameCommand cClear{}, cDraw{}, cPresent{};
    Expect(NativeRender::RecordClear(clear, cClear), "record clear");
    Expect(NativeRender::RecordDraw(pkt, cDraw), "record draw");
    Expect(NativeRender::RecordXfbPresent(xfb, cPresent), "record present");
    Expect(cClear.kind == NativeRender::CmdKind::Clear, "kind clear");
    Expect(cDraw.kind == NativeRender::CmdKind::Draw, "kind draw");
    Expect(cPresent.kind == NativeRender::CmdKind::XfbPresent, "kind present");
    Expect(cPresent.xfb.sw == 640 && cPresent.xfb.sh == 480, "xfb rect retained");

    const NativeRender::Frame& open = NativeRender::CurrentFrame();
    Expect(open.cmdCount() == 3, "3 commands");
    Expect(open.cmds[0].kind == NativeRender::CmdKind::Clear, "order[0]=clear");
    Expect(open.cmds[1].kind == NativeRender::CmdKind::Draw, "order[1]=draw");
    Expect(open.cmds[2].kind == NativeRender::CmdKind::XfbPresent, "order[2]=present");

    // Execute while commands are still resident (EndFrame drops the vector).
    std::string err;
    Expect(VkGx_ExecuteFrame(open, err), "execute");
    Expect(g_execOrder.size() == 3, "exec 3");
    Expect(g_execOrder[0] == NativeRender::CmdKind::Clear && g_execOrder[1] == NativeRender::CmdKind::Draw &&
               g_execOrder[2] == NativeRender::CmdKind::XfbPresent,
           "exec order clear→draw→present");

    Expect(NativeRender::EndFrame(), "end");
    Expect(NativeRender::LastSealedFrame().sealed, "sealed");

    NativeRenderTarget::ClearPrimary();
    Expect(!NativeRenderTarget::LookupAttachment(pkt.renderTarget->color), "shutdown drops color");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7w_vulkan_frame_presentation_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7w_vulkan_frame_presentation_test: ok\n");
    return 0;
}
