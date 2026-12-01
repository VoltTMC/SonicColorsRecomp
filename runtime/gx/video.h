#pragma once
// A7v — host display / present configuration (Vulkan-owned; no D3D11/DXGI types).
#include <cstdint>
#include <string>
#include <vector>

struct VideoConfig
{
    int windowWidth = 1280;
    int windowHeight = 720;
    int internalScale = 3;     // EFB resolution multiplier
    bool vsync = false;        // the game paces itself from VI interrupts
    bool widescreen = true;    // present 16:9
    bool integerScale = false; // present at integer multiples of 640×(360|480); letterbox remainder
    bool fullscreen = false;
};

struct VideoGpuAdapter
{
    std::string name; // display name
    std::string id;   // config value (Vulkan device-name substring)
};

extern VideoConfig g_videoConfig;

// Enumerate Vulkan-capable adapters for the settings UI (best-effort; may be empty).
std::vector<VideoGpuAdapter> Video_ListGpuAdapters();

void Video_SetFullscreen(bool on);
void Video_SetWindowSize(int width, int height);
// Host monitor refresh (Hz) for the game window; 0 if unknown. Independent of guest VI.
float Video_DisplayRefreshHz();
bool Video_VsyncEnabled();
bool Video_AllowTearing();
