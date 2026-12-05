// A115: layout reuse, sticky DrawCommand, trusted-index skip, assemble memset skip.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_shader_ir.h"
#include "../../runtime/render/native_vertex_layout.h"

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

static NativeShader::MaterialSnapshot MakeSnap(uint32_t colorComb)
{
    VSKey vs{};
    vs.components = 1 | 8;
    vs.numTexGens = 1;
    vs.numColorChans = 1;
    vs.texMtxInfo[0] = (0 << 4) | (5 << 7);
    vs.chan[0] = vs.chan[2] = 0x41;
    PSKey ps{};
    ps.numTevStages = 1;
    ps.numTexGens = 1;
    ps.colorComb[0] = colorComb;
    ps.alphaComb[0] = 0x00F000;
    ps.tevOrder[0] = 0x41;
    ps.alphaFunc = 7 | (7 << 3);
    ps.pixelFormat = 1;
    NativeShader::MaterialSnapshot s{};
    NativeShader::SnapshotFromGxKeys(vs, ps, s);
    return s;
}

static GfxDrawBatch MakeHost(uint32_t colorComb, float vs0)
{
    static HostVertex verts[3]{};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = verts;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.topo = GfxTopo::TriList;
    b.materialSnap = MakeSnap(colorComb);
    NativeShader::GxKeysFromSnapshot(b.materialSnap, b.vsKey, b.psKey);
    b.hasShaderKeys = true;
    b.vs.proj[0][0] = vs0;
    b.ps.colors[0][0] = (int32_t)(vs0 * 100.0f);
    b.pixelFormat = 1;
    b.colorWriteMask = 0xF;
    NativePipeline::CaptureStateSnapshot((uint16_t)(1u | (5u << 5) | (4u << 8)),
                                         (uint8_t)(1u | (3u << 1) | 0x10u), 1, 1, b.pipelineSnap);
    b.cull = GfxCull::Back;
    return b;
}

int main()
{
    NativeRender_ResetStats();
    NativeShader::ResetStats();

    GfxDrawBatch a = MakeHost(0x00F000, 1.0f);
    Expect(NativeRender_SealDrawBatch(a), "first seal");
    Expect(a.nativeVertexLayout != nullptr, "layout sealed");
    Expect(a.nativeDraw != nullptr, "draw cmd sealed");
    const NativeVertex::Layout* lay = a.nativeVertexLayout;
    const NativeDraw::Command* cmd = a.nativeDraw;

    // Second seal with pre-set interned layout → geomLayoutReuse.
    GfxDrawBatch b = MakeHost(0x00F000, 1.0f);
    b.nativeVertexLayout = lay;
    Expect(NativeRender_SealDrawBatch(b), "second seal");
    Expect(NativeRender_Stats().geomLayoutReuse >= 1, "layout reuse");
    Expect(b.nativeDraw == cmd, "sticky draw command");
    Expect(NativeRender_Stats().drawCmdStickyReuse >= 1, "cmd sticky counter");

    // Assemble memset skip on non-empty packet.
    NativeDrawPacket pkt{};
    Expect(NativeRender_AssembleDrawPacket(b, pkt), "assemble");
    Expect(pkt.sealed, "packet sealed");
    Expect(NativeRender_Stats().asmMemsetSkip >= 1, "memset skip");

    // Bounds change forces new Command (not sticky).
    GfxDrawBatch c = MakeHost(0x00F000, 1.0f);
    c.nativeVertexLayout = lay;
    static uint32_t idx6[6] = {0, 1, 2, 0, 2, 1};
    c.indices = idx6;
    c.indexCount = 6;
    Expect(NativeRender_SealDrawBatch(c), "index count change");
    Expect(c.nativeDraw != cmd, "new command for new indexCount");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a115_seal_opt_test OK\n");
    return 0;
}
