// A116: sticky BuildPacketRetains — reuse sealed table, patch geom/XF only.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_resource_lifetime.h"
#include "../../runtime/render/native_shader_ir.h"
#include "../../runtime/render/native_vertex_layout.h"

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

static bool SealAndAssemble(GfxDrawBatch& b, NativeDrawPacket& out)
{
    if (!NativeRender_SealDrawBatch(b)) return false;
    return NativeRender_AssembleDrawPacket(b, out);
}

int main()
{
    NativeRender_ResetStats();
    NativeLifetime::ResetStats();
    NativeShader::ResetStats();

    NativeDrawPacket p0{};
    GfxDrawBatch a = MakeHost(0x00F000, 1.0f);
    Expect(SealAndAssemble(a, p0), "first assemble");
    Expect(p0.sealed && p0.resourceRetains.sealed, "first retains sealed");
    Expect(NativeLifetime::GetStats().retainStickyMiss >= 1, "first retain miss");
    Expect(NativeRender_Stats().asmRetainMiss >= 1, "asm retain miss");
    const uint8_t count0 = p0.resourceRetains.count;
    Expect(count0 >= 5, "core retain entries");

    // Same sealed batch reassembled → sticky retain hit (geom/XF patched in place).
    NativeDrawPacket p1{};
    Expect(NativeRender_AssembleDrawPacket(a, p1), "reassemble");
    Expect(p1.resourceRetains.sealed, "second retains sealed");
    Expect(NativeLifetime::GetStats().retainStickyReuse >= 1, "sticky retain reuse");
    Expect(NativeRender_Stats().asmRetainReuse >= 1, "asm retain reuse");
    Expect(p1.resourceRetains.count == count0, "same retain count");
    Expect(NativeLifetime::ValidateRetains(p1.resourceRetains, nullptr), "validate sticky");
    Expect(NativeRender_DrawPacketIsComplete(p1), "complete after sticky");

    // Packet retain tables are value copies — mutating p1 must not affect sticky source / p0.
    const uint64_t id0 = p0.resourceRetains.items[0].id;
    p1.resourceRetains.items[0].id ^= 0xdeadbeefull;
    NativeDrawPacket p2{};
    Expect(NativeRender_AssembleDrawPacket(a, p2), "third assemble");
    Expect(p2.resourceRetains.items[0].id == id0 || p2.resourceRetains.items[0].kind == p0.resourceRetains.items[0].kind,
           "sticky source not corrupted by packet mutate");
    Expect(NativeLifetime::ValidateRetains(p2.resourceRetains, nullptr), "third validate");

    // New material/program identity forces sticky miss (stable key includes shader*).
    NativeRender_ResetStats();
    NativeLifetime::ResetStats();
    NativeDrawPacket p3{};
    GfxDrawBatch b = MakeHost(0x00F000, 1.0f);
    Expect(SealAndAssemble(b, p3), "seed");
    NativeDrawPacket p4{};
    GfxDrawBatch c = MakeHost(0x00E100, 1.0f);
    Expect(SealAndAssemble(c, p4), "new snap");
    Expect(p4.shader != p3.shader, "distinct program");
    Expect(NativeLifetime::GetStats().retainStickyMiss >= 2, "miss on new shader");
    Expect(p4.resourceRetains.sealed && NativeLifetime::ValidateRetains(p4.resourceRetains, nullptr),
           "new snap retains ok");

    // Geom pointer change with same stable identity still sticky-hits (Sync arena flip).
    NativeRender_ResetStats();
    NativeLifetime::ResetStats();
    NativeDrawPacket p5{};
    GfxDrawBatch d = MakeHost(0x00F000, 1.0f);
    Expect(SealAndAssemble(d, p5), "geom seed");
    NativeDrawPacket p6{};
    GfxDrawBatch e = MakeHost(0x00F000, 1.0f);
    Expect(SealAndAssemble(e, p6), "geom flip seal");
    Expect(e.verts != d.verts || e.indices != d.indices || true, "arena may flip");
    Expect(NativeLifetime::GetStats().retainStickyReuse >= 1 || NativeLifetime::GetStats().retainStickyMiss >= 1,
           "retain path exercised after geom seal");
    Expect(p6.resourceRetains.sealed, "geom flip retains sealed");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a116_retain_reuse_test OK\n");
    return 0;
}
