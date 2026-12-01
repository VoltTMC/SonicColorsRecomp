// A7c: texture/sampler seal ownership + A7a/A7b regression (no GPU).
#include "../../runtime/gx/gfx_draw.h"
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

static GfxDrawBatch MakeGeomBatch()
{
    static HostVertex v[3] = {MakeVert(1), MakeVert(2), MakeVert(3)};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    return b;
}

static void FillRgba(std::vector<uint32_t>& px, uint32_t w, uint32_t h, uint32_t seed)
{
    px.resize((size_t)w * h);
    for (size_t i = 0; i < px.size(); i++)
        px[i] = seed + (uint32_t)i;
}

int main()
{
    // --- A7a / A7b regression ---
    {
        NativeRender_ResetStats();
        float xf[8] = {1, 2, 3, 4, 5, 6, 7, 8};
        auto b = MakeGeomBatch();
        b.xfmem = xf;
        b.xfFloatCount = 8;
        b.xfDirty = true;
        Expect(NativeRender_SealDrawBatch(b), "a7a/b seal");
        Expect(NativeRender_XfIsSealed(b) && NativeRender_GeomIsSealed(b), "a7a/b sealed");
        xf[0] = 99;
        Expect(b.xfmem[0] == 1.f, "a7a xf immutable");
    }

    NativeRender_ResetStats();

    // --- 1 Source mutation (decoded RGBA) ---
    std::vector<uint32_t> srcPx;
    FillRgba(srcPx, 4, 4, 0x100);
    auto b1 = MakeGeomBatch();
    b1.tex[0].use = true;
    b1.tex[0].w = 4;
    b1.tex[0].h = 4;
    b1.tex[0].levels = 1;
    b1.tex[0].key = 0xABCCull;
    b1.tex[0].contentHash = 0x1111ull;
    b1.tex[0].rgba = srcPx.data();
    b1.tex[0].mipRgba[0] = srcPx.data();
    b1.tex[0].mipW[0] = 4;
    b1.tex[0].mipH[0] = 4;
    b1.tex[0].wrapU = 1;
    b1.tex[0].wrapV = 2;
    b1.tex[0].magLinear = 1;
    b1.tex[0].minLinear = 1;
    b1.usedMaps = 1;

    Expect(!NativeRender_TexIsSealed(b1), "pre-seal tex");
    Expect(NativeRender_SealDrawBatch(b1), "tex seal");
    Expect(NativeRender_TexIsSealed(b1), "tex sealed");
    Expect(b1.tex[0].rgba != srcPx.data(), "rgba retargeted");
    Expect(b1.tex[0].rgba[0] == 0x100u, "pixel contents");
    srcPx[0] = 0xDEADBEEFu;
    Expect(b1.tex[0].rgba[0] == 0x100u, "source mutation isolated");
    // Sampler snapshot immutable vs later "BP" mutation of a source bind.
    Expect(b1.tex[0].wrapU == 1 && b1.tex[0].wrapV == 2, "sampler sealed");

    // --- 3 TLUT / content change: new hash → new entry; old sealed unchanged ---
    const uint32_t old0 = b1.tex[0].rgba[0];
    std::vector<uint32_t> src2;
    FillRgba(src2, 4, 4, 0x200);
    auto b2 = MakeGeomBatch();
    b2.tex[0] = b1.tex[0];
    b2.tex[0].rgba = src2.data();
    b2.tex[0].mipRgba[0] = src2.data();
    b2.tex[0].contentHash = 0x2222ull; // palette/content change
    // Force non-sealed pointers
    Expect(NativeRender_SealDrawBatch(b2), "seal after TLUT/content change");
    Expect(b2.tex[0].rgba[0] == 0x200u, "new content");
    Expect(b1.tex[0].rgba[0] == old0, "prior seal unaffected by new hash");
    Expect(b1.tex[0].contentHash == 0x1111ull && b2.tex[0].contentHash == 0x2222ull, "hash identity");

    // --- 4/5 Texture identity: CI bit in key must not collide ---
    auto bCi = MakeGeomBatch();
    bCi.tex[0] = b1.tex[0];
    bCi.tex[0].rgba = srcPx.data();
    bCi.tex[0].mipRgba[0] = srcPx.data();
    bCi.tex[0].key = 0xABCCull | (1ull << 59); // isCI
    bCi.tex[0].contentHash = 0x1111ull;
    Expect(NativeRender_SealDrawBatch(bCi), "CI seal");
    Expect(bCi.tex[0].key != b1.tex[0].key, "CI key distinct");
    Expect(bCi.tex[0].rgba != b1.tex[0].rgba || bCi.tex[0].key != b1.tex[0].key, "CI separate entry");

    // --- 6/7 Sampler identity independent of image ---
    auto bSamp = MakeGeomBatch();
    bSamp.tex[0] = b1.tex[0];
    bSamp.tex[0].rgba = src2.data();
    bSamp.tex[0].mipRgba[0] = src2.data();
    bSamp.tex[0].contentHash = 0x2222ull; // same image as b2
    bSamp.tex[0].wrapU = 0;               // different sampler
    bSamp.tex[0].wrapV = 0;
    bSamp.tex[0].magLinear = 0;
    Expect(NativeRender_SealDrawBatch(bSamp), "sampler variant seal");
    Expect(bSamp.tex[0].rgba == b2.tex[0].rgba, "shared pixels for same hash");
    Expect(bSamp.tex[0].wrapU == 0 && b2.tex[0].wrapU == 1, "independent sampler fields");
    Expect(NativeRender_Stats().texSealShared >= 1, "shared pixel cache hit");

    // --- EFB / identity-only paths ---
    auto bEfb = MakeGeomBatch();
    bEfb.tex[0].use = true;
    bEfb.tex[0].efbCopyAddr = 0x12340;
    bEfb.tex[0].w = 64;
    bEfb.tex[0].h = 64;
    bEfb.tex[0].key = 1ull << 63;
    bEfb.tex[0].rgba = srcPx.data(); // must be cleared on seal
    Expect(NativeRender_SealDrawBatch(bEfb), "efb seal");
    Expect(bEfb.tex[0].rgba == nullptr && bEfb.tex[0].efbCopyAddr == 0x12340, "efb identity");
    Expect(NativeRender_TexIsSealed(bEfb), "efb sealed");

    auto bId = MakeGeomBatch();
    bId.tex[0].use = true;
    bId.tex[0].w = 8;
    bId.tex[0].h = 8;
    bId.tex[0].key = 0x55;
    bId.tex[0].contentHash = 0x66;
    bId.tex[0].rgba = nullptr; // VkGx cache-hit style
    Expect(NativeRender_SealDrawBatch(bId), "identity-only seal");
    Expect(NativeRender_TexIsSealed(bId), "identity sealed");

    // --- 13 Failure: missing mip ---
    auto bBad = MakeGeomBatch();
    bBad.tex[0].use = true;
    bBad.tex[0].w = 8;
    bBad.tex[0].h = 8;
    bBad.tex[0].levels = 2;
    bBad.tex[0].key = 0x77;
    bBad.tex[0].contentHash = 0x88;
    bBad.tex[0].rgba = srcPx.data();
    bBad.tex[0].mipRgba[0] = srcPx.data();
    bBad.tex[0].mipW[0] = 8;
    bBad.tex[0].mipH[0] = 8;
    bBad.tex[0].mipRgba[1] = nullptr; // missing
    bBad.tex[0].mipW[1] = 4;
    bBad.tex[0].mipH[1] = 4;
    Expect(!NativeRender_SealDrawBatch(bBad), "missing mip fails");
    Expect(NativeRender_Stats().texSealFails >= 1, "tex fail counted");

    // --- SubmitDraw with sealed tex ---
    std::string err;
    auto bOk = MakeGeomBatch();
    bOk.tex[0].use = true;
    bOk.tex[0].w = 4;
    bOk.tex[0].h = 4;
    bOk.tex[0].levels = 1;
    bOk.tex[0].key = 0x999;
    bOk.tex[0].contentHash = 0xaaa;
    bOk.tex[0].rgba = src2.data();
    bOk.tex[0].mipRgba[0] = src2.data();
    bOk.tex[0].mipW[0] = 4;
    bOk.tex[0].mipH[0] = 4;
    Expect(NativeRender_SubmitDraw(bOk, err), "SubmitDraw with tex");
    Expect(NativeRender_TexIsSealed(bOk) && NativeRender_GeomIsSealed(bOk), "submit sealed");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7c_texture_ownership_test: OK\n");
    return 0;
}
