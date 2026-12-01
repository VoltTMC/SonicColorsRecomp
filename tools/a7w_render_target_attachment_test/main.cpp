// A7w: colour/depth attachment identity after seal (no GPU).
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
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand&, std::string&) { return true; }
bool VkGx_ExecuteFrame(const NativeRender::Frame&, std::string&) { return true; }
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest&, std::string&) { return true; }

int main()
{
    NativeRenderTarget::ResetStats();
    NativeLifetime::ResetStats();

    NativeRenderTarget::PublishPrimary(1920, 1584, 3, NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm,
                                       NativeRenderTarget::DepthFormat::D32_Sfloat);
    const NativeRenderTarget::Target* t = NativeRenderTarget::SealPrimary();
    Expect(t && t->sealed, "sealed primary");
    Expect(t->width == 1920 && t->height == 1584, "EFB size (scale 3)");
    Expect(t->color.acquired && t->depth.acquired, "both acquired");
    Expect(t->color.imageId != t->depth.imageId, "distinct attachments");
    Expect(t->color.generation == 3 && t->depth.generation == 3, "matching generation");
    Expect(NativeRenderTarget::LookupAttachment(t->color), "color lookup");
    Expect(NativeRenderTarget::LookupAttachment(t->depth), "depth lookup");
    Expect(NativeRenderTarget::AttachmentsLive(*t), "attachments live");

    // Stale generation must not resolve to the replacement (A7t contract retained).
    NativeRenderTarget::AttachmentRef stale = t->color;
    NativeRenderTarget::PublishPrimary(1920, 1584, 4);
    Expect(!NativeRenderTarget::LookupAttachment(stale), "stale generation miss");
    const NativeRenderTarget::Target* t2 = NativeRenderTarget::SealPrimary();
    Expect(t2 && t2->color.generation == 4, "replacement gen");
    Expect(t2->color.imageId == stale.imageId, "stable image id");

    NativeRenderTarget::ClearPrimary();
    Expect(!NativeRenderTarget::LookupAttachment(t2->color), "cleared");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7w_render_target_attachment_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7w_render_target_attachment_test: ok\n");
    return 0;
}
