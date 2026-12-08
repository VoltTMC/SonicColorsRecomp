#pragma once
// A7u — GX compatibility facade over the native Vulkan backend.
// Prefer including render/vulkan/vulkan_backend.h from native/render code.
// This header adds GX staging-type adapters (GfxDrawBatch / legacy GfxEfbCopy).
#include "../../render/vulkan/vulkan_backend.h"
#include "../gfx_draw.h"

// Compatibility: assemble packet from an already-sealed GfxDrawBatch, then DrawPacket.
bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error);

// A187: DX11 A4A-shaped — live GfxDrawBatch → draw without Seal/Assemble/retain tax.
bool VkGx_DrawIndexedLive(GfxDrawBatch& batch, std::string& error);

// Legacy GfxEfbCopyRequest adapter → NativeEfbCopyRequest.
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest& req, std::string& error);
