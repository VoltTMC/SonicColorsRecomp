// A7b: vertex/index seal ownership + A7a XF regression (no GPU required).
// A7h: sealed verts are packed NativeVertex bytes (not HostVertex[]).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/vertex_loader.h"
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

static HostVertex MakeVert(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    v.pos[1] = x + 1.f;
    v.pos[2] = x + 2.f;
    v.col[0] = 0xFF00FF00u;
    return v;
}

static float SealedPosX(const GfxDrawBatch& b, uint32_t vi = 0)
{
    if (!b.verts || !b.nativeVertexLayout || vi >= b.vertCount) return 0.f;
    const auto* lay = b.nativeVertexLayout;
    for (uint32_t i = 0; i < lay->attrCount; i++)
    {
        if (lay->attrs[i].semantic != NativeVertex::Semantic::Position) continue;
        const float* p = (const float*)((const uint8_t*)b.verts + (size_t)vi * lay->stride + lay->attrs[i].offset);
        return p[0];
    }
    return 0.f;
}

static void RunA7aRegression()
{
    NativeRender_ResetStats();
    float guestXf[0x680];
    for (uint32_t i = 0; i < 0x680; i++)
        guestXf[i] = (float)i * 0.25f;

    GfxDrawBatch batch{};
    batch.xfmem = guestXf;
    batch.xfFloatCount = 0x680;
    batch.xfDirty = true;
    Expect(NativeRender_SealDrawBatch(batch), "a7a seal ok");
    Expect(NativeRender_XfIsSealed(batch), "a7a xf sealed");
    guestXf[0] = 999.f;
    Expect(batch.xfmem[0] == 0.f, "a7a xf immutable");
    Expect(NativeRender_Stats().xfSeals == 1, "a7a xf seal count");
}

int main()
{
    RunA7aRegression();

    NativeRender_ResetStats();

    std::vector<HostVertex> srcV = {MakeVert(1.f), MakeVert(2.f), MakeVert(3.f)};
    std::vector<uint32_t> srcI = {0, 1, 2, 0, 2, 1};
    GfxDrawBatch a{};
    a.verts = srcV.data();
    a.vertCount = (uint32_t)srcV.size();
    a.vertStride = (uint32_t)sizeof(HostVertex);
    a.indices = srcI.data();
    a.indexCount = (uint32_t)srcI.size();
    a.xfmem = nullptr;

    Expect(!NativeRender_GeomIsSealed(a), "pre-seal geom not sealed");
    Expect(NativeRender_SealDrawBatch(a), "geom seal ok");
    Expect(NativeRender_GeomIsSealed(a), "geom sealed");
    Expect(a.verts != srcV.data() && a.indices != srcI.data(), "geom retargeted");
    Expect(a.vertCount == 3 && a.indexCount == 6, "counts preserved");
    Expect(SealedPosX(a, 1) == 2.f && a.indices[3] == 0, "byte contents");
    Expect(a.vertStride == a.nativeVertexLayout->stride, "packed stride");
    Expect(a.vertStride < sizeof(HostVertex), "packed smaller");

    srcV[1].pos[0] = 777.f;
    srcI[3] = 99;
    Expect(SealedPosX(a, 1) == 2.f, "vert mutation isolated");
    Expect(a.indices[3] == 0, "index mutation isolated");
    Expect(NativeRender_Stats().geomSeals == 1, "one geom seal");
    Expect(NativeRender_Stats().vertSealBytes == 3ull * a.vertStride, "vert bytes");
    Expect(NativeRender_Stats().indexSealBytes == 6 * sizeof(uint32_t), "index bytes");
    srcI[3] = 0; // restore valid source indices for subsequent seals (A7j validates)

    {
        auto tmpV = srcV;
        auto tmpI = srcI;
        GfxDrawBatch b{};
        b.verts = tmpV.data();
        b.vertCount = (uint32_t)tmpV.size();
        b.vertStride = (uint32_t)sizeof(HostVertex);
        b.indices = tmpI.data();
        b.indexCount = (uint32_t)tmpI.size();
        Expect(NativeRender_SealDrawBatch(b), "seal before destroy");
        const float x0 = SealedPosX(b, 0);
        const uint32_t i0 = b.indices[0];
        tmpV.clear();
        tmpV.shrink_to_fit();
        tmpI.clear();
        tmpI.shrink_to_fit();
        Expect(SealedPosX(b, 0) == x0 && b.indices[0] == i0, "valid after source destroy");
        Expect(NativeRender_GeomIsSealed(b), "still sealed after destroy");
    }

    std::vector<HostVertex> v1 = {MakeVert(10.f)};
    std::vector<uint32_t> i1 = {0, 0, 0};
    std::vector<HostVertex> v2 = {MakeVert(20.f), MakeVert(21.f)};
    std::vector<uint32_t> i2 = {0, 1, 0};
    GfxDrawBatch d1{};
    d1.verts = v1.data();
    d1.vertCount = 1;
    d1.vertStride = (uint32_t)sizeof(HostVertex);
    d1.indices = i1.data();
    d1.indexCount = 3;
    GfxDrawBatch d2{};
    d2.verts = v2.data();
    d2.vertCount = 2;
    d2.vertStride = (uint32_t)sizeof(HostVertex);
    d2.indices = i2.data();
    d2.indexCount = 3;
    Expect(NativeRender_SealDrawBatch(d1), "seal d1");
    const void* p1 = d1.verts;
    const uint32_t* pi1 = d1.indices;
    const float d1x = SealedPosX(d1, 0);
    Expect(NativeRender_SealDrawBatch(d2), "seal d2");
    Expect(SealedPosX(d2, 0) == 20.f && d2.vertCount == 2, "d2 contents");
    Expect(d1x == 10.f && pi1[2] == 0, "d1 slot intact after d2 seal");
    Expect(p1 != d2.verts, "distinct slots");

    std::vector<HostVertex> v3 = {MakeVert(30.f)};
    std::vector<uint32_t> i3 = {0, 0, 0};
    GfxDrawBatch d3{};
    d3.verts = v3.data();
    d3.vertCount = 1;
    d3.vertStride = (uint32_t)sizeof(HostVertex);
    d3.indices = i3.data();
    d3.indexCount = 3;
    Expect(NativeRender_SealDrawBatch(d3), "seal d3");
    Expect(SealedPosX(d3, 0) == 30.f, "d3 contents");
    Expect(NativeRender_GeomIsSealed(d2), "d2 still sealed in other slot");

    const uint64_t sealsBefore = NativeRender_Stats().geomSeals;
    Expect(NativeRender_SealDrawBatch(d3), "re-seal sealed");
    Expect(NativeRender_Stats().geomAlreadySealed >= 1, "geom already sealed");
    Expect(NativeRender_Stats().geomSeals == sealsBefore, "no extra geom copy");

    GfxDrawBatch empty{};
    empty.vertCount = 0;
    empty.indexCount = 0;
    empty.verts = srcV.data();
    empty.indices = srcI.data();
    Expect(NativeRender_SealDrawBatch(empty), "empty seal ok");
    Expect(empty.verts == nullptr && empty.indices == nullptr, "empty cleared");
    Expect(NativeRender_Stats().geomEmpty >= 1, "empty counted");

    GfxDrawBatch bad{};
    bad.verts = srcV.data();
    bad.vertCount = 1;
    bad.indices = nullptr;
    bad.indexCount = 3;
    Expect(!NativeRender_SealDrawBatch(bad), "null indices fails");
    Expect(bad.verts == nullptr && bad.indexCount == 0, "bad cleared");
    Expect(NativeRender_Stats().geomSealFails >= 1, "fail counted");

    GfxDrawBatch huge{};
    HostVertex one = MakeVert(0.f);
    uint32_t oneI = 0;
    huge.verts = &one;
    huge.vertCount = 0x4000000u;
    huge.indices = &oneI;
    huge.indexCount = 3;
    Expect(!NativeRender_SealDrawBatch(huge), "oversized fails");
    Expect(huge.verts == nullptr, "oversized cleared");

    NativeRender_ResetStats();
    GfxDrawBatch bad2{};
    bad2.verts = srcV.data();
    bad2.vertCount = 2;
    bad2.indices = nullptr;
    bad2.indexCount = 4;
    std::string err;
    Expect(!NativeRender_SubmitDraw(bad2, err), "SubmitDraw fails on bad geom");
    Expect(NativeRender_Stats().drawFails >= 1, "drawFails");
    Expect(NativeRender_Stats().drawsSubmitted == 0, "no submit on seal fail");
    Expect(bad2.indices == nullptr, "no stale source after fail");

    float xf[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    GfxDrawBatch ok{};
    ok.verts = srcV.data();
    ok.vertCount = 3;
    ok.vertStride = (uint32_t)sizeof(HostVertex);
    ok.indices = srcI.data();
    ok.indexCount = 6;
    ok.xfmem = xf;
    ok.xfFloatCount = 8;
    ok.xfDirty = true;
    Expect(NativeRender_SubmitDraw(ok, err), "SubmitDraw ok");
    Expect(NativeRender_GeomIsSealed(ok) && NativeRender_XfIsSealed(ok), "both sealed");
    srcV[0].pos[0] = -1.f;
    xf[0] = -1.f;
    Expect(SealedPosX(ok, 0) == 1.f && ok.xfmem[0] == 1.f, "submit snapshots independent");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7b_geom_ownership_test: OK\n");
    return 0;
}
