// A7u — GX compatibility adapters for the native Vulkan backend.
// Translates GX staging types (GfxDrawBatch / GfxEfbCopyRequest) into sealed
// native requests. The Vulkan backend itself does not include gfx_draw.h.
#include "vk_gx.h"
#include "../native_render.h"

#include <string>

void VkGx_NoteGxCompatDraw();

bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error)
{
    NativeDrawPacket packet{};
    if (!NativeRender_AssembleDrawPacket(batch, packet))
    {
        error = "VkGx_Draw: AssembleDrawPacket failed";
        return false;
    }
    VkGx_NoteGxCompatDraw();
    return VkGx_DrawPacket(packet, error);
}

bool VkGx_DrawIndexedLive(GfxDrawBatch& batch, std::string& error)
{
    VkGx_NoteGxCompatDraw();
    return NativeRender_SubmitDrawLive(batch, error);
}
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest& req, std::string& error)
{
    NativeEfbCopyRequest native{};
    native.sx = req.sx;
    native.sy = req.sy;
    native.sw = req.sw;
    native.sh = req.sh;
    native.destKey = req.destAddr;
    native.fmt = req.fmt;
    native.intensity = req.intensity;
    native.depthSrc = req.depthSrc;
    native.half = req.half;
    native.gxFrame = req.gxFrame;
    native.ramHash = req.ramHash;
    native.ramSize = req.ramSize;
    native.hasRamFingerprint = req.hasRamFingerprint;
    return VkGx_CopyEfbToTexture(native, error);
}
