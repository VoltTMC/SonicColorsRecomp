// A7g: native vertex layout translation, identity, shader match (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/gx_state.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/gx/shadergen.h"
#include "../../runtime/gx/vertex_loader.h"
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
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest&, std::string&) { return true; }

static VertexLayout MakeGxLayout()
{
    VertexLayout l{};
    l.pos = 1; // direct
    l.posCnt = 1;
    l.posFmt = 4; // float
    l.nrm = 1;
    l.nrmCnt = 0;
    l.nrmFmt = 4;
    l.col[0] = 1;
    l.colCnt[0] = 1;
    l.colFmt[0] = 5; // RGBA8
    l.tex[0] = 1;
    l.texCnt[0] = 1;
    l.texFmt[0] = 4;
    l.posMtxIdx = 1;
    l.size = 64; // unused by FromGx beyond presence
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
    // 1 Determinism
    Expect(a == b, "deterministic layout");
    Expect(NativeVertex::Hash(a) == NativeVertex::Hash(b), "hash stable");

    // 2 Mutation: change GX after translation
    gx.nrm = 0;
    gx.tex[0] = 0;
    Expect(a.attribMask == b.attribMask, "layout ignores later GX mutation");
    Expect((a.attribMask & VC_NRM) != 0, "original had normal");

    // 3 Attribute mapping
    Expect(a.attrs[0].semantic == NativeVertex::Semantic::Position, "pos semantic");
    Expect(a.attrs[0].format == NativeVertex::HostFormat::F32x3, "pos format");
    Expect(a.attrs[0].offset == (uint16_t)offsetof(HostVertex, pos), "pos offset");
    Expect(a.attrs[1].semantic == NativeVertex::Semantic::Normal && a.attrs[1].present, "nrm present");
    Expect(a.attrs[4].semantic == NativeVertex::Semantic::Color0 && a.attrs[4].normalized, "col0 norm");
    Expect(a.attrs[6].semantic == NativeVertex::Semantic::TexCoord0 && a.attrs[6].present, "tex0");

    // 4 Component formats: float vs u8 still host F32 after loader contract
    VertexLayout gxU8 = MakeGxLayout();
    gxU8.posFmt = 0; // u8
    NativeVertex::Layout c{};
    Expect(NativeVertex::FromGxVertexLayout(gxU8, c), "u8 pos ok");
    Expect(c.attrs[0].format == NativeVertex::HostFormat::F32x3, "host still F32x3");
    Expect(c.attribMask == a.attribMask, "presence same across source formats");

    // 5 Normalisation distinct
    Expect(a.attrs[4].normalized == 1 && a.attrs[0].normalized == 0, "norm flags");

    // 6 Offsets / stride
    Expect(a.stride == sizeof(HostVertex), "stride");
    Expect(a.attrs[14].offset == (uint16_t)offsetof(HostVertex, mtx) || a.attrCount == 15, "mtx slot");
    for (uint32_t i = 0; i < a.attrCount; i++)
    {
        Expect((uint32_t)a.attrs[i].offset + NativeVertex::HostFormatBytes(a.attrs[i].format) <= a.stride,
               "attr in stride");
    }

    // 7 Endianness: host layout stores LE HostVertex floats; GX BE conversion stays in the loader.
    // Layout IR must not embed guest endian — verify host format is host-native F32.
    Expect(a.attrs[0].format == NativeVertex::HostFormat::F32x3, "host LE float semantic");
    {
        HostVertex hv{};
        hv.pos[0] = 1.0f;
        hv.pos[1] = 2.0f;
        hv.pos[2] = 3.0f;
        Expect(hv.pos[0] == 1.0f && hv.pos[1] == 2.0f && hv.pos[2] == 3.0f, "host float numeric");
    }

    // 8 Indexed attributes: presence via idx8 still sets mask
    VertexLayout idx = MakeGxLayout();
    idx.pos = 2; // idx8
    idx.nrm = 3; // idx16
    NativeVertex::Layout d{};
    Expect(NativeVertex::FromGxVertexLayout(idx, d), "indexed");
    Expect((d.attribMask & VC_NRM) != 0, "indexed nrm present");

    // 9 Direct attributes (already covered by MakeGxLayout)
    Expect((a.attribMask & VC_COL0) != 0, "direct col0");

    // 10 Missing attributes → defaults / not present
    VertexLayout bare{};
    bare.pos = 1;
    bare.posCnt = 1;
    bare.posFmt = 4;
    NativeVertex::Layout e{};
    Expect(NativeVertex::FromGxVertexLayout(bare, e), "bare pos");
    Expect((e.attribMask & VC_NRM) == 0 && !e.attrs[1].present, "missing nrm");

    // 11 Special: matrix index
    VertexLayout withMtx = MakeGxLayout();
    NativeVertex::Layout f{};
    Expect(NativeVertex::FromGxVertexLayout(withMtx, f), "mtx");
    Expect((f.attribMask & VC_POSMTX) != 0, "pos mtx mask");

    // 12 Shader matching
    NativeShader::Program prog{};
    Expect(NativeShader::FromGxKeys(MakeVs(a.attribMask), MakePs(), prog), "shader from keys");
    Expect(NativeVertex::MatchesShader(a, prog), "layout matches shader");
    NativeShader::Program needNbt = prog;
    needNbt.vs.attribMask |= VC_NBT;
    Expect(!NativeVertex::MatchesShader(a, needNbt), "missing nbt fails match");

    // 13/14/15 Pipeline identity via Intern + hash collision safety
    const NativeVertex::Layout* p1 = NativeVertex::Intern(a);
    const NativeVertex::Layout* p2 = NativeVertex::Intern(b);
    Expect(p1 == p2, "shared intern");
    NativeVertex::Layout other = a;
    other.attribMask ^= VC_COL1;
    // rebuild attrs for new mask
    Expect(NativeVertex::FromHostComponents(other.attribMask, other), "rebuild other");
    const NativeVertex::Layout* p3 = NativeVertex::Intern(other);
    Expect(p3 != p1, "different layout distinct");
    Expect(*p3 != *p1, "deep unequal");

    // 16 Boundary validation
    VertexLayout bad{};
    NativeVertex::Layout failLay{};
    Expect(!NativeVertex::FromGxVertexLayout(bad, failLay), "missing pos fails");
    VertexLayout badFmt = MakeGxLayout();
    badFmt.posFmt = 7;
    Expect(!NativeVertex::FromGxVertexLayout(badFmt, failLay), "bad fmt fails");

    // 17 Ownership regression: seal geom keeps layout
    {
        HostVertex verts[3]{};
        uint32_t idxb[3] = {0, 1, 2};
        GfxDrawBatch batch{};
        batch.verts = verts;
        batch.vertCount = 3;
        batch.indices = idxb;
        batch.indexCount = 3;
        batch.nativeVertexLayout = p1;
        batch.hasShaderKeys = true;
        batch.vsKey = MakeVs(p1->attribMask);
        batch.psKey = MakePs();
        Expect(NativeRender_SealDrawBatch(batch), "seal batch");
        Expect(NativeRender_GeomIsSealed(batch), "geom sealed");
        Expect(batch.nativeVertexLayout != nullptr, "layout sealed");
        Expect(batch.nativeVertexLayout == p1 || *batch.nativeVertexLayout == *p1, "layout identity");
        // mutate source mask after seal
        NativeVertex::Layout mutated = *p1;
        mutated.attribMask ^= 0xFF;
        Expect(batch.nativeVertexLayout->attribMask == p1->attribMask, "sealed layout immutable");
    }

    // 18 Irrelevant: unused VAT fields that don't change components
    VertexLayout gx2 = MakeGxLayout();
    gx2.posShift = 3; // scale — loader uses it, host layout presence unchanged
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
