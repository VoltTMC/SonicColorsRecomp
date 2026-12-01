// A7r: ordered native frame command stream (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_resource_lifetime.h"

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
    b.tex[0].use = true;
    b.tex[0].key = 0xA701;
    b.tex[0].contentHash = 0xBEEF;
    b.tex[0].w = 8;
    b.tex[0].h = 8;
    b.usedMaps = 1;
    return b;
}

int main()
{
    NativeRender::ResetFrameStats();
    NativeLifetime::ResetStats();
    NativeRender_ResetStats();

    Expect(NativeRender::BeginFrame(10), "begin");
    Expect(NativeRender::CurrentFrameId() == 10, "frame id");
    Expect(NativeRender::FrameIsOpen(), "open");

    NativeClearRequest clearIn{};
    clearIn.x0 = 0;
    clearIn.y0 = 0;
    clearIn.x1 = 10;
    clearIn.y1 = 10;
    clearIn.clearColor = true;
    NativeClearRequest clear{};
    Expect(NativeRender_SealClear(clearIn, clear), "seal clear");
    Expect(clear.target && clear.target->sealed, "clear has target");
    NativeRender::FrameCommand cClear{};
    Expect(NativeRender::RecordClear(clear, cClear), "record clear");
    Expect(cClear.kind == NativeRender::CmdKind::Clear && cClear.ordinal == 0, "clear ord0");

    auto batch = MakeBatch();
    Expect(NativeRender_SealDrawBatch(batch), "seal");
    NativeDrawPacket pkt{};
    Expect(NativeRender_AssembleDrawPacket(batch, pkt), "assemble");
    Expect(pkt.renderTarget && pkt.renderTarget->sealed, "draw has target");
    NativeRender::FrameCommand cDraw{};
    Expect(NativeRender::RecordDraw(pkt, cDraw), "record draw");
    Expect(cDraw.kind == NativeRender::CmdKind::Draw && cDraw.ordinal == 1, "draw after clear");
    Expect(cDraw.draw == &pkt, "draw ptr live");

    NativeEfbCopyRequest efbIn{};
    efbIn.sx = 0;
    efbIn.sy = 0;
    efbIn.sw = 16;
    efbIn.sh = 16;
    efbIn.destKey = 0x55;
    NativeEfbCopyRequest efb{};
    Expect(NativeRender_SealEfbCopy(efbIn, efb), "seal efb");
    Expect(efb.sourceTarget && efb.sourceTarget->sealed, "efb has source");
    NativeRender::FrameCommand cEfb{};
    Expect(NativeRender::RecordEfbCopy(efb, cEfb), "record efb");
    Expect(cEfb.ordinal == 2, "efb ord");

    NativeXfbPresentRequest xfb{};
    xfb.sx = 0;
    xfb.sy = 0;
    xfb.sw = 640;
    xfb.sh = 480;
    NativeRender::FrameCommand cXfb{};
    Expect(NativeRender::RecordXfbPresent(xfb, cXfb), "record xfb");
    Expect(cXfb.ordinal == 3, "xfb last");

    const auto& fr = NativeRender::CurrentFrame();
    Expect(fr.cmdCount() == 4, "4 cmds");
    Expect(fr.cmds[0].kind == NativeRender::CmdKind::Clear, "order clear");
    Expect(fr.cmds[1].kind == NativeRender::CmdKind::Draw, "order draw");
    Expect(fr.cmds[2].kind == NativeRender::CmdKind::EfbCopy, "order efb");
    Expect(fr.cmds[3].kind == NativeRender::CmdKind::XfbPresent, "order xfb");
    Expect(fr.retains.sealed && fr.retains.count > 0, "frame retains");

    // Sealed command values immutable from caller mutation of source request
    clear.x1 = 999;
    Expect(cClear.clear.x1 == 10, "clear sealed copy");
    Expect(cClear.clear.target == clear.target, "clear target retained");

    Expect(NativeRender::EndFrame(), "end");
    Expect(!NativeRender::FrameIsOpen(), "closed");
    Expect(NativeRender::LastSealedFrame().sealed, "last sealed");
    Expect(NativeRender::LastSealedFrame().cmds.empty(), "cmds dropped after end");
    Expect(NativeRender::GetFrameStats().framesEnded == 1, "ended stat");

    // Failed record cannot partially publish
    Expect(NativeRender::BeginFrame(11), "begin2");
    NativeDrawPacket bad{};
    NativeRender::FrameCommand cBad{};
    Expect(!NativeRender::RecordDraw(bad, cBad), "bad draw fails");
    Expect(NativeRender::CurrentFrame().cmdCount() == 0, "no partial cmd");

    // Cancel releases — reseal clear after prior mutation of local copy fields
    clearIn.x1 = 10;
    Expect(NativeRender_SealClear(clearIn, clear), "reseal clear");
    Expect(NativeRender::RecordClear(clear, cClear), "clear2");
    Expect(NativeRender::CancelFrame(), "cancel");
    Expect(!NativeRender::FrameIsOpen(), "cancelled");
    Expect(NativeRender::GetFrameStats().framesCancelled == 1, "cancel stat");

    // High-level facades record through Submit/Clear/Present
    NativeRender::ResetFrameStats();
    {
        NativeClearRequest c{};
        c.x1 = 1;
        c.y1 = 1;
        c.clearColor = true;
        std::string err;
        Expect(NativeRender_Clear(c, err), "facade clear");
        Expect(NativeRender::FrameIsOpen() || NativeRender::GetFrameStats().cmdsClear >= 1, "clear recorded");
        NativeXfbPresentRequest x{};
        x.sw = 2;
        x.sh = 2;
        Expect(NativeRender_PresentXfb(x, err), "facade xfb ends frame");
        Expect(NativeRender::GetFrameStats().framesEnded >= 1, "xfb ended frame");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7r_native_frame_stream_test: PASS\n");
    return 0;
}
