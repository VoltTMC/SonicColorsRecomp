#pragma once
#include <imgui.h>

#include <string>

struct SDL_Renderer;

// Web images for the mod browser (GameBanana thumbnails and screenshots): downloaded and
// decoded on a worker thread, uploaded as SDL_Texture for the launcher SDL_Renderer.

// The renderer of the launcher UI; nullptr releases every texture (before that renderer goes away).
void UiImage_SetRenderer(SDL_Renderer* renderer);
ImTextureID UiImage_Get(const std::string& url, ImVec2* size = nullptr);
