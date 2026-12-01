// A7t: exact native attachment resource ownership (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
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

    // 1–3: sealed target retains exact independent colour/depth attachments
    NativeRenderTarget::PublishPrimary(640, 528, 7);
    const NativeRenderTarget::Target* t = NativeRenderTarget::SealPrimary();
    Expect(t && t->sealed && t->color.acquired && t->depth.acquired, "acquired");
    Expect(t->color.imageId == NativeRenderTarget::kPrimaryColorImageId, "color id");
    Expect(t->depth.imageId == NativeRenderTarget::kPrimaryDepthImageId, "depth id");
    Expect(t->color.generation == 7 && t->depth.generation == 7, "att gens");
    Expect(t->color.role == NativeRenderTarget::AttachmentRole::Color, "color role");
    Expect(t->depth.role == NativeRenderTarget::AttachmentRole::Depth, "depth role");
    Expect(t->color.imageId != t->depth.imageId, "independent ids");
    Expect(NativeRenderTarget::LookupAttachment(t->color), "lookup color");
    Expect(NativeRenderTarget::LookupAttachment(t->depth), "lookup depth");
    Expect(NativeRenderTarget::AttachmentsLive(*t), "attachments live");

    // 4–5: generation change invalidates; no silent resolve to replacement
    NativeRenderTarget::AttachmentRef oldColor = t->color;
    NativeRenderTarget::PublishPrimary(640, 528, 8);
    Expect(!NativeRenderTarget::LookupAttachment(oldColor), "stale color miss");
    Expect(!NativeRenderTarget::AttachmentsLive(*t), "old target not live");
    const NativeRenderTarget::Target* t2 = NativeRenderTarget::SealPrimary();
    Expect(t2 && t2->color.generation == 8, "new gen");
    Expect(t2->color.imageId == oldColor.imageId && t2->color.generation != oldColor.generation,
           "same id new gen");

    // 6: failed seal cannot publish partial — unacquired colour
    NativeRenderTarget::Target bad = *t2;
    bad.sealed = 0;
    bad.color.acquired = 0;
    const NativeRenderTarget::Target* badOut = nullptr;
    Expect(!NativeRenderTarget::SealTarget(bad, badOut), "unacquired seal fails");
    Expect(badOut == nullptr, "no partial target");

    // 7–10: packets retain original target across replacement; clear/efb use sealed
    NativeRenderTarget::PublishPrimary(640, 528, 9);
    auto batch = MakeBatch();
    Expect(NativeRender_SealDrawBatch(batch), "seal batch");
    NativeDrawPacket pktA{};
    Expect(NativeRender_AssembleDrawPacket(batch, pktA), "pktA");
    Expect(pktA.renderTarget && pktA.renderTarget->color.generation == 9, "pktA gen9");
    Expect(NativeLifetime::TableContains(pktA.resourceRetains, NativeLifetime::Kind::ColorAttachment,
                                         NativeRenderTarget::kPrimaryColorImageId),
           "retain color att");
    Expect(NativeLifetime::TableContains(pktA.resourceRetains, NativeLifetime::Kind::DepthAttachment,
                                         NativeRenderTarget::kPrimaryDepthImageId),
           "retain depth att");

    NativeRenderTarget::PublishPrimary(1280, 1056, 10);
    Expect(pktA.renderTarget->width == 640 && pktA.renderTarget->color.generation == 9,
           "pktA immutable");
    NativeDrawPacket pktB{};
    Expect(NativeRender_AssembleDrawPacket(batch, pktB), "pktB");
    Expect(pktB.renderTarget->generation == 10 && pktB.renderTarget != pktA.renderTarget, "pktB new");
    NativeDrawPacket pktC{};
    Expect(NativeRender_AssembleDrawPacket(batch, pktC), "pktC");
    Expect(pktC.renderTarget == pktB.renderTarget, "shared target");

    NativeClearRequest cin{};
    cin.x1 = 4;
    cin.y1 = 4;
    cin.clearColor = true;
    NativeClearRequest clear{};
    Expect(NativeRender_SealClear(cin, clear), "seal clear");
    Expect(clear.target == pktB.renderTarget, "clear uses live sealed");
    NativeEfbCopyRequest ein{};
    ein.sw = 8;
    ein.sh = 8;
    ein.destKey = 1;
    NativeEfbCopyRequest efb{};
    Expect(NativeRender_SealEfbCopy(ein, efb), "seal efb");
    Expect(efb.sourceTarget == clear.target, "efb source sealed");

    // 11–14: fence model — replacement invalidates lookup; retire waits all slots
    NativeLifetime::FenceEpochModel fem{};
    fem.Reset();
    const uint64_t cid = pktA.renderTarget->color.imageId;
    const uint64_t cgen = pktA.renderTarget->color.generation;
    Expect(!NativeLifetime::IsLive(
               {NativeLifetime::Kind::ColorAttachment, {}, cid, cgen}),
           "old color gen stale after Invalidate on replace");
    fem.BeginRecording(0);
    const uint64_t sid = fem.MarkSubmit(0);
    Expect(fem.QueueRetire(cid, cgen, sid), "queue");
    Expect(fem.DestroyReady() == 0, "blocked");
    fem.SignalComplete(0, sid);
    fem.SignalComplete(1, sid);
    fem.SignalComplete(2, sid);
    Expect(fem.DestroyReady() >= 1, "retired");

    // 15–18: cancel / shutdown
    Expect(NativeRender::BeginFrame(1), "begin");
    NativeRender::FrameCommand c0{}, c1{};
    Expect(NativeRender::RecordClear(clear, c0), "rec clear");
    Expect(NativeRender::RecordDraw(pktB, c1), "rec draw");
    Expect(c0.retains.count >= 3, "clear retains atts");
    Expect(NativeRender::CancelFrame(), "cancel");
    NativeRenderTarget::ClearPrimary();
    Expect(NativeRenderTarget::CurrentPrimary() == nullptr, "cleared");
    Expect(!NativeRenderTarget::LookupAttachment(pktB.renderTarget->color), "post-clear miss");

    // 19–21: pipeline identity independent of image generation
    NativePipeline::Description d{};
    d.schemaVersion = 1;
    d.colorFormat = NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm;
    d.depthFormat = NativeRenderTarget::DepthFormat::D32_Sfloat;
    d.sampleCount = 1;
    NativePipeline::Description d2 = d;
    Expect(d == d2, "pipe eq without image id");

    // Re-publish for facade sanity
    NativeRenderTarget::PublishPrimary(640, 528, 11);
    std::string err;
    NativeClearRequest c2{};
    c2.x1 = 1;
    c2.y1 = 1;
    c2.clearColor = true;
    Expect(NativeRender_Clear(c2, err), "facade clear");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7t_native_target_resources_test: PASS\n");
    return 0;
}
