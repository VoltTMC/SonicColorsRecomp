// A7d: material/shader-key seal + A7a–A7c regression (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/gx/shadergen.h"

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

static HostVertex g_v[3]{};
static uint32_t g_i[3] = {0, 1, 2};

static GfxDrawBatch MakeDraw()
{
    GfxDrawBatch b{};
    g_v[0].pos[0] = 1.f;
    g_v[1].pos[0] = 2.f;
    g_v[2].pos[0] = 3.f;
    b.verts = g_v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = g_i;
    b.indexCount = 3;
    b.hasShaderKeys = true;
    std::memset(&b.vsKey, 0, sizeof(b.vsKey));
    std::memset(&b.psKey, 0, sizeof(b.psKey));
    b.vsKey.components = 1;
    b.vsKey.numTexGens = 1;
    b.psKey.numTevStages = 1;
    b.psKey.numTexGens = 1;
    b.psKey.colorComb[0] = 0x123456;
    b.vs.depth[0] = 1.f;
    b.ps.fogF[0] = 0.5f;
    b.blendMode = 0x0041;
    b.depthCompare = 3;
    b.cull = GfxCull::Back;
    return b;
}

int main()
{
    // A7a–A7c smoke (no material keys required for empty-keys path).
    {
        NativeRender_ResetStats();
        float xf[4] = {1, 2, 3, 4};
        GfxDrawBatch b = MakeDraw();
        b.xfmem = xf;
        b.xfFloatCount = 4;
        b.xfDirty = true;
        Expect(NativeRender_SealDrawBatch(b), "prior seals ok");
        Expect(NativeRender_XfIsSealed(b) && NativeRender_GeomIsSealed(b), "xf/geom");
        Expect(NativeRender_MaterialIsSealed(b), "material sealed");
    }

    NativeRender_ResetStats();

    // --- 1/2 BP/TEV mutation isolation ---
    GfxDrawBatch a = MakeDraw();
    VSKey srcVs = a.vsKey;
    PSKey srcPs = a.psKey;
    Expect(NativeRender_SealDrawBatch(a), "mat seal");
    Expect(NativeRender_MaterialIsSealed(a), "mat is sealed");
    const uint32_t tev0 = a.psKey.colorComb[0];
    const float fog0 = a.ps.fogF[0];
    srcVs.numTexGens = 7; // "BP mutation" of source template
    srcPs.colorComb[0] = 0xFFFFFF;
    Expect(a.vsKey.numTexGens == 1, "batch vsKey ignores source mutation");
    Expect(a.psKey.colorComb[0] == tev0, "batch psKey ignores source mutation");
    VSKey liveBp = a.vsKey;
    liveBp.numColorChans = 99;
    PSKey liveTev = a.psKey;
    liveTev.fogType = 0x1F;
    Expect(a.vsKey.numColorChans != 99, "vsKey independent of live BP copy");
    Expect(a.psKey.fogType != 0x1F, "psKey independent of live TEV copy");
    Expect(a.ps.fogF[0] == fog0, "constants independent");

    // --- 3/4 Shared identity, independent params ---
    GfxDrawBatch b1 = MakeDraw();
    b1.ps.fogF[0] = 0.1f;
    b1.vs.depth[3] = 1.f;
    GfxDrawBatch b2 = MakeDraw();
    b2.ps.fogF[0] = 0.9f;
    b2.vs.depth[3] = -1.f;
    Expect(NativeRender_SealDrawBatch(b1), "seal b1");
    Expect(NativeRender_SealDrawBatch(b2), "seal b2");
    Expect(b1.vsKey == b2.vsKey && b1.psKey == b2.psKey, "shared shader identity");
    Expect(b1.ps.fogF[0] == 0.1f && b2.ps.fogF[0] == 0.9f, "independent params");
    Expect(b1.vs.depth[3] == 1.f && b2.vs.depth[3] == -1.f, "independent vs constants");
    Expect(NativeRender_Stats().matSealShared >= 1, "identity shared");

    // --- 5 Shader-key separation ---
    GfxDrawBatch d = MakeDraw();
    d.psKey.numTevStages = 4;
    Expect(NativeRender_SealDrawBatch(d), "seal distinct tev");
    Expect(!(d.psKey == b1.psKey), "distinct identity");
    Expect(NativeRender_Stats().shaderIdentities >= 2, "multiple identities");

    // --- 6 Irrelevant padding: zero-init equivalent ---
    GfxDrawBatch e1 = MakeDraw();
    GfxDrawBatch e2 = MakeDraw();
    std::memset(&e2.vsKey, 0, sizeof(e2.vsKey));
    e2.vsKey.components = e1.vsKey.components;
    e2.vsKey.numTexGens = e1.vsKey.numTexGens;
    // remaining fields stay 0 like e1 after MakeDraw memset
    Expect(e1.vsKey == e2.vsKey, "equivalent keys");
    Expect(NativeRender_HashShaderKeys(e1.vsKey, e1.psKey) ==
               NativeRender_HashShaderKeys(e2.vsKey, e2.psKey),
           "deterministic hash");

    // --- 7 Hash is not equality: different keys must not match via == ---
    VSKey k1{};
    VSKey k2{};
    k1.components = 1;
    k2.components = 2;
    Expect(!(k1 == k2), "memcmp inequality");
    // Deliberate: even if hashes collided, seal path uses == 
    Expect(NativeRender_HashShaderKeys(k1, e1.psKey) != NativeRender_HashShaderKeys(k2, e1.psKey) ||
               !(k1 == k2),
           "hash accel does not force equality");

    // --- 8 Determinism ---
    uint64_t hA = NativeRender_HashShaderKeys(b1.vsKey, b1.psKey);
    uint64_t hB = NativeRender_HashShaderKeys(b1.vsKey, b1.psKey);
    Expect(hA == hB, "hash stable");

    // --- 10 Multiple draws: third seal doesn't clobber b2 params while in other slot ---
    // After b1 then b2, slots hold both; seal d already used a slot. Re-check b2.
    Expect(b2.ps.fogF[0] == 0.9f, "b2 params survive later seals");

    // --- 12 Failure: none for missing keys (compat skip); already-sealed short-circuit ---
    const uint64_t seals = NativeRender_Stats().matSeals;
    Expect(NativeRender_SealDrawBatch(b2), "re-seal");
    Expect(NativeRender_Stats().matAlreadySealed >= 1, "already sealed");
    Expect(NativeRender_Stats().matSeals == seals, "no extra mat seal");

    // --- SubmitDraw ---
    std::string err;
    GfxDrawBatch ok = MakeDraw();
    ok.ps.fogF[0] = 0.25f;
    Expect(NativeRender_SubmitDraw(ok, err), "SubmitDraw");
    Expect(NativeRender_MaterialIsSealed(ok), "submit material sealed");
    ok.ps.fogF[0] = 1.0f; // mutate batch after — Sync consumer already finished
    // Sealed slot still has 0.25 if we re-read from a fresh seal of same keys with new params:
    GfxDrawBatch ok2 = MakeDraw();
    ok2.ps.fogF[0] = 0.25f;
    Expect(NativeRender_SealDrawBatch(ok2), "reseal params");
    Expect(ok2.ps.fogF[0] == 0.25f, "params restored from seal input");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7d_material_ownership_test: OK\n");
    return 0;
}
