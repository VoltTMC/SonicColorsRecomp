// A7m: EFB-copy freshness identity (boundary fingerprint; no guest PhysPtr in VK logic).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

using VkImageView = void*;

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
bool VkGx_QueryEfbCopyMeta(uint32_t, uint32_t&, uint32_t&, uint32_t&, uint32_t&) { return false; }
bool VkGx_LookupEfbCopy(const NativeEfbCopyLookup&, VkImageView&, uint32_t&, uint32_t&)
{
    return false;
}
void VkGx_InvalidateEfbCopy(uint32_t) {}

int main()
{
    NativeRender_ResetStats();

    // --- Freshness helper ---
    NativeEfbCopyLookup look{};
    look.destKey = 0x1000;
    look.gxFrame = 10;
    look.ramHash = 0xAABB;
    look.ramSize = 256;
    look.hasRamFingerprint = true;

    Expect(NativeEfb_FreshnessHit(look, 10, 0xAABB, 256), "same frame");
    Expect(NativeEfb_FreshnessHit(look, 9, 0xAABB, 256), "cross frame fp match");
    Expect(!NativeEfb_FreshnessHit(look, 9, 0xCCDD, 256), "cross frame fp mismatch");
    Expect(!NativeEfb_FreshnessHit(look, 9, 0xAABB, 128), "size mismatch");

    NativeEfbCopyLookup noFp = look;
    noFp.hasRamFingerprint = false;
    Expect(!NativeEfb_FreshnessHit(noFp, 9, 0xAABB, 256), "look missing fp");

    Expect(!NativeEfb_FreshnessHit(look, 9, 0xAABB, 0), "entry missing fp");

    NativeEfbCopyLookup skip{};
    skip.destKey = 0x1000;
    skip.gxFrame = ~0u;
    Expect(NativeEfb_FreshnessHit(skip, 1, 0, 0), "bind-path skip");

    // Equal fingerprints reuse; size difference distinguishes (collision-safe on size).
    NativeEfbCopyLookup collide = look;
    Expect(NativeEfb_FreshnessHit(collide, 8, 0xAABB, 256), "equal fp reuse");
    collide.ramSize = 255;
    Expect(!NativeEfb_FreshnessHit(collide, 8, 0xAABB, 256), "size distinguishes");

    // --- Boundary seal carries fingerprint ---
    NativeEfbCopyRequest req{};
    req.sx = 0;
    req.sy = 0;
    req.sw = 32;
    req.sh = 32;
    req.destKey = 0xABCDE0;
    req.fmt = 6;
    req.gxFrame = 3;
    req.ramSize = 4096;
    req.ramHash = 0x1234567890ABCDEFULL;
    req.hasRamFingerprint = true;
    NativeEfbCopyRequest sealed{};
    Expect(NativeRender_SealEfbCopy(req, sealed), "seal");
    req.ramHash = 0;
    Expect(sealed.ramHash == 0x1234567890ABCDEFULL && sealed.hasRamFingerprint, "fp immutable");

    std::string err;
    Expect(NativeRender_CopyEfb(sealed, err), "copy facade");

    NativeEfbCopyRequest bad = sealed;
    bad.destKey = 0;
    NativeEfbCopyRequest badOut{};
    Expect(!NativeRender_SealEfbCopy(bad, badOut), "missing destKey fails");

    // Regression: NativeDrawPacket type still distinct
    Expect(!std::is_same_v<NativeEfbCopyLookup, NativeEfbCopyRequest>, "lookup != copy req");

    if (g_fails)
    {
        std::fprintf(stderr, "%d failures\n", g_fails);
        return 1;
    }
    std::printf("scr_a7m_efb_freshness_test: OK\n");
    return 0;
}
