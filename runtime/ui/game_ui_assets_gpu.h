#pragma once
// The game's UI art (game_ui_assets.h) as ImGui textures, for the overlay's renderer:
// D3D11 (as ui_image.cpp) or Vulkan (ImGui_ImplVulkan_AddTexture, overlay_vk.cpp).
#include "game_ui_assets.h"

#include <imgui.h>

#include <string>
#include <string_view>

struct ID3D11Device;

// The archive from the installed disc (files/sonic2010_0.cpk), loaded on first use and kept.
// base is "ui_option" (the language from Config::language is added: ui/ui_option_e.arc) or a
// full CPK path ("ui/ui_game_e.arc"). nullptr when it cannot be read (logged once).
// Any thread.
const GameUiPack* GameUiAssets_Pack(const std::string& base);

// The D3D11 device the overlay draws with (call next to UiImage_SetDevice); nullptr releases
// the D3D11 textures. Not needed for Vulkan.
void GameUiAssets_SetD3D11Device(ID3D11Device* device);

// A texture of a pack's project as an ImGui texture of the current ImGui renderer, made on
// first use; a null id when that is not possible. ImGui (render) thread only. On Vulkan the
// first use uploads with a one-off submit on the graphics queue and waits for it.
ImTextureID GameUiAssets_Texture(const GameUiPack* pack, std::string_view project, uint32_t index);

// A cast's default sprite, ready for ImDrawList::AddImage: texture, UVs, and its size in the
// 640x480 layout. False when the cast is missing or has no image.
struct GameUiDrawSprite
{
    ImTextureID texture{};
    ImVec2 uv0, uv1, size;
};
bool GameUiAssets_Sprite(const std::string& base, std::string_view project, std::string_view scene,
                         std::string_view cast, GameUiDrawSprite& out);

// Releases every texture (before the ImGui renderer shuts down). Packs stay loaded.
void GameUiAssets_ReleaseGpu();
