#pragma once
// A7u / A190 — GX compatibility facade over the native Vulkan backend.
// Prefer including render/vulkan/vulkan_backend.h from native/render code.
// This header adds GX staging-type adapters (GfxDrawBatch / legacy GfxEfbCopy).
#include "../../render/gx_immediate_draw.h"
#include "../../render/vulkan/vulkan_backend.h"
#include "../gfx_draw.h"

// Compatibility: assemble packet from an already-sealed GfxDrawBatch, then DrawPacket.
// Production Flush uses VkGx_DrawIndexedA4A (DX11 A4A); this remains for tests.
bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error);

// A190: DX11 A4A — live POD → shaders/PSO/upload/DrawIndexed (no Seal/Assemble/retain).
// Declared in gx_immediate_draw.h; implemented in vk_gx_compat.cpp.

// A187/A190: fill GxImmediateDraw from batch → DrawIndexedA4A.
bool VkGx_DrawIndexedLive(GfxDrawBatch& batch, std::string& error);

// Legacy GfxEfbCopyRequest adapter → NativeEfbCopyRequest.
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest& req, std::string& error);
