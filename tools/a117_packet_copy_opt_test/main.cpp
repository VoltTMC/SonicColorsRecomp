// A117: LastDrawPacket payload copy skip + sticky retain in-place geom/XF patch.
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_resource_lifetime.h"
#include "../../runtime/render/native_shader_ir.h"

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

static NativeDrawPacket& LastMutable()
{
    return const_cast<NativeDrawPacket&>(NativeRender_LastDrawPacket());
}

static uint64_t GeomVertsId(const NativeLifetime::RetainTable& t)
{
    for (uint8_t i = 0; i < t.count; i++)
        if (t.items[i].kind == NativeLifetime::Kind::GeomVerts) return t.items[i].id;
    return 0;
}

static uint64_t XfId(const NativeLifetime::RetainTable& t)
{
    for (uint8_t i = 0; i < t.count; i++)
        if (t.items[i].kind == NativeLifetime::Kind::XfSnapshot) return t.items[i].id;
    return 0;
}

static bool PayloadEqual(const NativeDrawPacket& a, const NativeDrawPacket& b)
{
    if (a.hasShaderParams != b.hasShaderParams || a.hasShaderKeys != b.hasShaderKeys) return false;
    if (a.usedMaps != b.usedMaps) return false;
    if (a.hasShaderParams &&
        std::memcmp(&a.shaderParams, &b.shaderParams, sizeof(a.shaderParams)) != 0)
        return false;
    if (a.hasShaderKeys && (std::memcmp(&a.vsKey, &b.vsKey, sizeof(a.vsKey)) != 0 ||
                            std::memcmp(&a.psKey, &b.psKey, sizeof(a.psKey)) != 0))
        return false;
    for (int i = 0; i < 8; i++)
    {
        if (std::memcmp(&a.tex[i], &b.tex[i], sizeof(a.tex[i])) != 0) return false;
    }
    return true;
}

int main()
{
    // Defaults: SCR_A117_PACKET_COPY_OPT / A116 / A115 are ON (no setenv — MinGW lacks it).

    NativeRender_ResetStats();
    NativeLifetime::ResetStats();

    GfxDrawBatch a = MakeHost(0x00F000, 1.0f);
    Expect(NativeRender_SealDrawBatch(a), "seal");
    Expect(NativeRender_AssembleDrawPacket(a, LastMutable()), "seed assemble into Last");
    Expect(LastMutable().sealed && LastMutable().resourceRetains.sealed, "seed sealed");
    Expect(NativeLifetime::GetStats().retainStickyMiss >= 1, "first retain miss");
    const uint64_t missAfterSeed = NativeLifetime::GetStats().retainStickyMiss;
    const uint64_t reuseAfterSeed = NativeLifetime::GetStats().retainStickyReuse;

    // Do not ResetStats here — that clears sticky retain (same as A116 test).
    // Identical reassemble into LastDrawPacket → payload skips + in-place retain patch.
    Expect(NativeRender_AssembleDrawPacket(a, LastMutable()), "identical reassemble");
    Expect(NativeRender_Stats().asmTexCopySkip >= 1, "tex payload copy skip");
    Expect(NativeLifetime::GetStats().retainStickyReuse > reuseAfterSeed, "sticky retain reuse");
    Expect(NativeLifetime::GetStats().retainInPlacePatch >= 1, "retain in-place patch");
    Expect(NativeRender_Stats().asmRetainInPlace >= 1, "asm retain in-place");
    Expect(NativeRender_DrawPacketIsComplete(LastMutable()), "complete after skip");

    // Fresh-packet assemble must match payload; sticky copies table (not in-place).
    NativeDrawPacket optPkt = LastMutable();
    const uint64_t inPlaceBefore = NativeLifetime::GetStats().retainInPlacePatch;
    NativeDrawPacket ref{};
    Expect(NativeRender_AssembleDrawPacket(a, ref), "ref assemble");
    Expect(PayloadEqual(optPkt, ref), "opt vs ref payload");
    Expect(ref.resourceRetains.sealed && NativeLifetime::ValidateRetains(ref.resourceRetains, nullptr),
           "ref retains");
    Expect(NativeLifetime::GetStats().retainInPlacePatch == inPlaceBefore,
           "fresh packet does not in-place");

    // Geom pointer change on sealed batch refreshes geom retain id (sticky still hits).
    const uint64_t reuseBeforeGeom = NativeLifetime::GetStats().retainStickyReuse;
    HostVertex vertsB[3]{};
    const uint64_t geomId0 = GeomVertsId(LastMutable().resourceRetains);
    a.verts = vertsB;
    Expect(NativeRender_AssembleDrawPacket(a, LastMutable()), "geom flip assemble");
    Expect(NativeLifetime::GetStats().retainStickyReuse > reuseBeforeGeom, "sticky after geom flip");
    Expect(LastMutable().verts == vertsB, "packet verts pointer updated");
    const uint64_t geomId1 = GeomVertsId(LastMutable().resourceRetains);
    Expect(geomId1 != 0 && geomId1 != geomId0, "geom retain id refreshed");
    Expect(NativeLifetime::ValidateRetains(LastMutable().resourceRetains, nullptr), "geom retains ok");

    // XF generation change refreshes XF retain id under sticky/in-place.
    if (a.xfmem && a.xfFloatCount)
    {
        const uint64_t reuseBeforeXf = NativeLifetime::GetStats().retainStickyReuse;
        const uint64_t xf0 = XfId(LastMutable().resourceRetains);
        a.xfGeneration = a.xfGeneration + 7;
        Expect(NativeRender_AssembleDrawPacket(a, LastMutable()), "xf gen assemble");
        Expect(NativeLifetime::GetStats().retainStickyReuse > reuseBeforeXf, "sticky after xf");
        Expect(LastMutable().xfGeneration == a.xfGeneration, "xf gen on packet");
        const uint64_t xf1 = XfId(LastMutable().resourceRetains);
        Expect(xf1 != xf0, "xf retain id refreshed");
        Expect(NativeLifetime::ValidateRetains(LastMutable().resourceRetains, nullptr), "xf retains ok");
    }

    // Shader identity miss must not sticky-reuse.
    NativeRender_ResetStats();
    NativeLifetime::ResetStats();
    GfxDrawBatch d = MakeHost(0x00E100, 1.0f);
    Expect(NativeRender_SealDrawBatch(d), "new snap seal");
    Expect(NativeRender_AssembleDrawPacket(d, LastMutable()), "new snap assemble");
    Expect(NativeLifetime::GetStats().retainStickyMiss >= 1, "miss on new shader");
    Expect(LastMutable().shader != optPkt.shader, "distinct program");
    (void)missAfterSeed;

    // Sync SubmitDraw path remains correct and value-isolated.
    std::string err;
    GfxDrawBatch f0 = MakeHost(0x00F000, 1.0f);
    GfxDrawBatch f1 = MakeHost(0x00F000, 2.0f);
    Expect(NativeRender_SubmitDraw(f0, err), "order 0");
    NativeDrawPacket s0 = NativeRender_LastDrawPacket();
    Expect(NativeRender_SubmitDraw(f1, err), "order 1");
    NativeDrawPacket s1 = NativeRender_LastDrawPacket();
    Expect(s0.shaderParams.vertex.projection[0][0] != s1.shaderParams.vertex.projection[0][0],
           "order params differ");
    Expect(NativeLifetime::ValidateRetains(s0.resourceRetains, nullptr), "s0 retains");
    Expect(NativeLifetime::ValidateRetains(s1.resourceRetains, nullptr), "s1 retains");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a117_packet_copy_opt_test OK\n");
    return 0;
}
