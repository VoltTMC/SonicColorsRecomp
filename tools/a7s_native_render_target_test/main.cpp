// A7s: native render-target / attachment ownership (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_render_target.h"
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
    NativeRenderTarget::ResetStats();
    NativeLifetime::ResetStats();
    NativeRender_ResetStats();
    NativeRender::ResetFrameStats();

    // 1–2: deterministic identity + equality
    NativeRenderTarget::PublishPrimary(640, 528, 3);
    const NativeRenderTarget::Target* a = NativeRenderTarget::SealPrimary();
    const NativeRenderTarget::Target* b = NativeRenderTarget::SealPrimary();
    Expect(a && b && a == b, "interned primary shared");
    Expect(a->sealed && a->targetId == NativeRenderTarget::kPrimaryEfbTargetId, "primary id");
    Expect(a->generation == 3 && a->width == 640 && a->height == 528, "dims/gen");
    Expect(a->color.used && a->depth.used, "colour+depth");
    Expect(a->compat.colorFormat == NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm, "color fmt");
    Expect(a->compat.depthFormat == NativeRenderTarget::DepthFormat::D32_Sfloat, "depth fmt");
    Expect(a->compat.sampleCount == 1, "samples");
    Expect(*a == *b, "equality");

    // 3–6: attachment identity + sample compatibility
    Expect(a->color.imageId == NativeRenderTarget::kPrimaryColorImageId, "color image id");
    Expect(a->depth.imageId == NativeRenderTarget::kPrimaryDepthImageId, "depth image id");
    NativeRenderTarget::Compatibility pipe = a->compat;
    Expect(NativeRenderTarget::CompatibleWithPipeline(*a, pipe), "compat ok");
    pipe.sampleCount = 4;
    Expect(!NativeRenderTarget::CompatibleWithPipeline(*a, pipe), "incompat samples");

    // 7–8: pipeline formats from primary; incompatible configs differ
    NativePipeline::Description d1{};
    d1.schemaVersion = 1;
    d1.colorFormat = NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm;
    d1.depthFormat = NativeRenderTarget::DepthFormat::D32_Sfloat;
    d1.sampleCount = 1;
    NativePipeline::Description d2 = d1;
    d2.colorFormat = NativeRenderTarget::ColorFormat::R8G8B8A8_Unorm;
    Expect(!(d1 == d2), "pipe key includes color format");

    // 9–12: sealed packets retain exact target; replacement cannot mutate old seals
    auto batch = MakeBatch();
    Expect(NativeRender_SealDrawBatch(batch), "seal batch");
    NativeDrawPacket pkt1{};
    Expect(NativeRender_AssembleDrawPacket(batch, pkt1), "assemble1");
    Expect(pkt1.renderTarget == a, "packet target is sealed primary");
    Expect(NativeLifetime::TableContains(pkt1.resourceRetains, NativeLifetime::Kind::RenderTarget,
                                         NativeLifetime::MixId(a->targetId, a->generation)),
           "retain RT");

    NativeRenderTarget::PublishPrimary(1280, 1056, 4); // replacement
    Expect(NativeRenderTarget::GetStats().replacements >= 1, "replacement counted");
    const NativeRenderTarget::Target* c = NativeRenderTarget::SealPrimary();
    Expect(c && c != a && c->generation == 4 && c->width == 1280, "new primary");
    Expect(pkt1.renderTarget == a && pkt1.renderTarget->width == 640, "old packet target immutable");
    Expect(!NativeRenderTarget::MatchesPrimary(*pkt1.renderTarget), "old target not live");

    NativeDrawPacket pkt2{};
    Expect(NativeRender_AssembleDrawPacket(batch, pkt2), "assemble2");
    Expect(pkt2.renderTarget == c, "new packet uses new primary");
    Expect(pkt1.renderTarget != pkt2.renderTarget, "packets keep distinct sealed targets");

    // Multiple packets may share one target
    NativeDrawPacket pkt3{};
    Expect(NativeRender_AssembleDrawPacket(batch, pkt3), "assemble3");
    Expect(pkt3.renderTarget == pkt2.renderTarget, "shared target");

    // 13–16: clear / EFB / XFB
    NativeRenderTarget::PublishPrimary(640, 528, 5);
    const NativeRenderTarget::Target* live = NativeRenderTarget::SealPrimary();
    NativeClearRequest clearIn{};
    clearIn.x1 = 8;
    clearIn.y1 = 8;
    clearIn.clearColor = true;
    clearIn.clearDepth = true;
    NativeClearRequest clear{};
    Expect(NativeRender_SealClear(clearIn, clear), "seal clear");
    Expect(clear.target == live, "clear target");
    NativeEfbCopyRequest efbIn{};
    efbIn.sw = 16;
    efbIn.sh = 16;
    efbIn.destKey = 0x42;
    NativeEfbCopyRequest efb{};
    Expect(NativeRender_SealEfbCopy(efbIn, efb), "seal efb");
    Expect(efb.sourceTarget == live, "efb source");

    NativeXfbPresentRequest xfb{};
    xfb.sw = 640;
    xfb.sh = 480;
    NativeXfbPresentRequest xfbSealed{};
    Expect(NativeRender_SealXfbPresent(xfb, xfbSealed), "seal xfb");
    // XFB has no render-target field — independent of EFB target identity.
    Expect(xfbSealed.sw == 640, "xfb independent");

    // Ordering: clear → draw → efb → xfb (fresh packet against live primary)
    NativeDrawPacket fresh{};
    Expect(NativeRender_AssembleDrawPacket(batch, fresh), "fresh pkt");
    Expect(fresh.renderTarget == live, "fresh live target");
    Expect(NativeRender::BeginFrame(1), "begin");
    NativeRender::FrameCommand c0{}, c1{}, c2{}, c3{};
    Expect(NativeRender::RecordClear(clear, c0), "rec clear");
    Expect(NativeRender::RecordDraw(fresh, c1), "rec draw");
    Expect(NativeRender::RecordEfbCopy(efb, c2), "rec efb");
    Expect(NativeRender::RecordXfbPresent(xfbSealed, c3), "rec xfb");
    Expect(c0.ordinal < c1.ordinal && c1.ordinal < c2.ordinal && c2.ordinal < c3.ordinal, "order");
    Expect(c0.clear.target == live && c2.efb.sourceTarget == live, "cmds keep targets");
    Expect(c1.draw && c1.draw->renderTarget == live, "draw cmd target");

    // Failed seal cannot produce partial clear
    NativeClearRequest badClear = clearIn;
    badClear.x1 = -1;
    NativeClearRequest badOut{};
    Expect(!NativeRender_SealClear(badClear, badOut), "bad clear fails");
    Expect(badOut.target == nullptr && !badOut.clearColor, "no partial clear");

    // Unsealed clear cannot enter frame
    NativeClearRequest bare{};
    bare.x1 = 1;
    bare.y1 = 1;
    bare.clearColor = true;
    NativeRender::FrameCommand junk{};
    const uint32_t before = NativeRender::CurrentFrame().cmdCount();
    Expect(!NativeRender::RecordClear(bare, junk), "bare clear rejected");
    Expect(NativeRender::CurrentFrame().cmdCount() == before, "no partial insert");

    // Lifetime: invalidate RT id; old retain becomes stale; fence model still drains
    const uint64_t rtId = NativeLifetime::MixId(live->targetId, live->generation);
    NativeLifetime::Invalidate(NativeLifetime::Kind::RenderTarget, rtId);
    NativeLifetime::Handle h{NativeLifetime::Kind::RenderTarget, {}, rtId,
                             NativeLifetime::CurrentGeneration(NativeLifetime::Kind::RenderTarget, rtId) - 1};
    Expect(!NativeLifetime::IsLive(h), "stale after invalidate");

    NativeLifetime::FenceEpochModel fem{};
    fem.Reset();
    fem.BeginRecording(0);
    const uint64_t sid = fem.MarkSubmit(0);
    Expect(fem.QueueRetire(rtId, live->generation, sid), "queue retire");
    Expect(fem.DestroyReady() == 0, "blocked until all slots complete");
    fem.SignalComplete(0, sid);
    Expect(fem.DestroyReady() == 0, "still blocked while other slots lag");
    fem.SignalComplete(1, sid);
    fem.SignalComplete(2, sid);
    Expect(fem.DestroyReady() >= 1, "retire after all-slot fences");

    Expect(NativeRender::CancelFrame(), "cancel");

    // Shutdown-style: clear published primary
    NativeRenderTarget::ClearPrimary();
    Expect(NativeRenderTarget::CurrentPrimary() == nullptr, "cleared");
    const NativeRenderTarget::Target* def = NativeRenderTarget::SealPrimary();
    Expect(def && def->width == 640 && def->generation == 1, "default after clear");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7s_native_render_target_test: PASS\n");
    return 0;
}
