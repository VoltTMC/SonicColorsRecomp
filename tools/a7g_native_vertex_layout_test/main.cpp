// A7g/A7h: native vertex layout translation + packed-stream identity (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/gx/vertex_loader.h"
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

static VertexLayout MakeGxLayout()
{
    VertexLayout l{};
    l.pos = 1;
    l.posCnt = 1;
    l.posFmt = 4;
    l.nrm = 1;
    l.nrmCnt = 0;
    l.nrmFmt = 4;
    l.col[0] = 1;
    l.colCnt[0] = 1;
    l.colFmt[0] = 5;
    l.tex[0] = 1;
    l.texCnt[0] = 1;
    l.texFmt[0] = 4;
    l.posMtxIdx = 1;
    l.size = 64;
    return l;
}

static VSKey MakeVs(uint32_t comps)
{
    VSKey k{};
    k.components = comps;
    k.numTexGens = 1;
    k.numColorChans = 1;
    k.chan[0] = 0x41;
    k.chan[2] = 0x41;
    k.texMtxInfo[0] = (0 << 4) | (5 << 7);
    return k;
}

static PSKey MakePs()
{
    PSKey k{};
    k.numTevStages = 1;
    k.numTexGens = 1;
    k.colorComb[0] = 0x00F000;
    k.alphaComb[0] = 0x00F000;
    k.tevOrder[0] = 0x41;
    k.alphaFunc = 7 | (7 << 3);
    k.pixelFormat = 1;
    return k;
}

int main()
{
    NativeVertex::ResetStats();
    NativeShader::ResetStats();
    NativeRender_ResetStats();

    VertexLayout gx = MakeGxLayout();
    NativeVertex::Layout a{}, b{};
    Expect(NativeVertex::FromGxVertexLayout(gx, a), "translate a");
    Expect(NativeVertex::FromGxVertexLayout(gx, b), "translate b");
    Expect(a == b, "deterministic layout");
    Expect(NativeVertex::Hash(a) == NativeVertex::Hash(b), "hash stable");
    Expect(a.schemaVersion == 2, "packed schema");
    Expect(a.stride < sizeof(HostVertex), "packed smaller than HostVertex");

    gx.nrm = 0;
    gx.tex[0] = 0;
    Expect((a.attribMask & VC_NRM) != 0, "original had normal");

    Expect(a.attrs[0].semantic == NativeVertex::Semantic::Position, "pos semantic");
    Expect(a.attrs[0].format == NativeVertex::HostFormat::F32x3, "pos format");
    Expect(a.attrs[0].offset == 0, "pos at 0");
    Expect(a.attrs[0].location == 0, "pos loc");

    bool foundNrm = false, foundCol = false, foundTex = false, foundMtx = false;
    for (uint32_t i = 0; i < a.attrCount; i++)
    {
        if (a.attrs[i].semantic == NativeVertex::Semantic::Normal && a.attrs[i].present)
            foundNrm = true;
        if (a.attrs[i].semantic == NativeVertex::Semantic::Color0 && a.attrs[i].normalized)
            foundCol = true;
        if (a.attrs[i].semantic == NativeVertex::Semantic::TexCoord0 && a.attrs[i].present)
            foundTex = true;
        if (a.attrs[i].semantic == NativeVertex::Semantic::MatrixIndices)
            foundMtx = true;
    }
    Expect(foundNrm && foundCol && foundTex && foundMtx, "attr mapping");

    VertexLayout gxU8 = MakeGxLayout();
    gxU8.posFmt = 0;
    NativeVertex::Layout c{};
    Expect(NativeVertex::FromGxVertexLayout(gxU8, c), "u8 pos ok");
    Expect(c.attrs[0].format == NativeVertex::HostFormat::F32x3, "host still F32x3");
    Expect(c.attribMask == a.attribMask, "presence same across source formats");

    for (uint32_t i = 0; i < a.attrCount; i++)
        Expect((uint32_t)a.attrs[i].offset + NativeVertex::HostFormatBytes(a.attrs[i].format) <= a.stride,
               "attr in stride");

    Expect(a.attrs[0].format == NativeVertex::HostFormat::F32x3, "host LE float semantic");

    VertexLayout idx = MakeGxLayout();
    idx.pos = 2;
    idx.nrm = 3;
    NativeVertex::Layout d{};
    Expect(NativeVertex::FromGxVertexLayout(idx, d), "indexed");
    Expect((d.attribMask & VC_NRM) != 0, "indexed nrm present");

    VertexLayout bare{};
    bare.pos = 1;
    bare.posCnt = 1;
    bare.posFmt = 4;
    NativeVertex::Layout e{};
    Expect(NativeVertex::FromGxVertexLayout(bare, e), "bare pos");
    Expect((e.attribMask & VC_NRM) == 0, "missing nrm");
    Expect(e.stride < a.stride, "bare smaller stride");

    Expect((a.attribMask & VC_POSMTX) != 0, "pos mtx mask");

    NativeShader::Program prog{};
    Expect(NativeShader::FromGxKeys(MakeVs(a.attribMask), MakePs(), prog), "shader from keys");
    Expect(NativeVertex::MatchesShader(a, prog), "layout matches shader");
    NativeShader::Program needNbt = prog;
    needNbt.vs.attribMask |= VC_NBT;
    Expect(!NativeVertex::MatchesShader(a, needNbt), "missing nbt fails match");

    const NativeVertex::Layout* p1 = NativeVertex::Intern(a);
    const NativeVertex::Layout* p2 = NativeVertex::Intern(b);
    Expect(p1 == p2, "shared intern");
    NativeVertex::Layout other{};
    Expect(NativeVertex::FromHostComponents(a.attribMask ^ VC_COL1, other), "rebuild other");
    const NativeVertex::Layout* p3 = NativeVertex::Intern(other);
    Expect(p3 != p1 && *p3 != *p1, "different layout distinct");

    VertexLayout bad{};
    NativeVertex::Layout failLay{};
    Expect(!NativeVertex::FromGxVertexLayout(bad, failLay), "missing pos fails");
    VertexLayout badFmt = MakeGxLayout();
    badFmt.posFmt = 7;
    Expect(!NativeVertex::FromGxVertexLayout(badFmt, failLay), "bad fmt fails");

    {
        HostVertex verts[3]{};
        uint32_t idxb[3] = {0, 1, 2};
        GfxDrawBatch batch{};
        batch.verts = verts;
        batch.vertCount = 3;
        batch.vertStride = (uint32_t)sizeof(HostVertex);
        batch.indices = idxb;
        batch.indexCount = 3;
        batch.hasShaderKeys = true;
        batch.vsKey = MakeVs(p1->attribMask);
        batch.psKey = MakePs();
        Expect(NativeRender_SealDrawBatch(batch), "seal batch");
        Expect(NativeRender_GeomIsSealed(batch), "geom sealed");
        Expect(batch.nativeVertexLayout != nullptr, "layout sealed");
        Expect(batch.vertStride == batch.nativeVertexLayout->stride, "stride sealed");
        Expect(batch.vertStride < sizeof(HostVertex), "packed after seal");
    }

    VertexLayout gx2 = MakeGxLayout();
    gx2.posShift = 3;
    NativeVertex::Layout g2{};
    Expect(NativeVertex::FromGxVertexLayout(gx2, g2), "shift");
    Expect(g2.attribMask == a.attribMask && g2.stride == a.stride, "shift irrelevant to layout id");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a7g_native_vertex_layout_test: PASS\n");
    return 0;
}
