// A7v — host display helpers for Vulkan (no D3D11/DXGI device).
#include "video.h"
#include "../config.h"
#include "../log.h"
#include "../platform/window.h"
#include "../render/vulkan/vk_device.h"

#include <vector>

VideoConfig g_videoConfig;

std::vector<VideoGpuAdapter> Video_ListGpuAdapters()
{
    std::vector<VideoGpuAdapter> out;
    std::vector<VkDeviceInfo> devs;
    std::string err;
    if (!Vk_ListDevices(devs, err))
    {
        LOG_WARN("video: Vulkan adapter list failed: {}", err);
        return out;
    }
    for (const auto& d : devs)
    {
        VideoGpuAdapter a{};
        a.name = d.name;
        a.id = d.name; // free-text match for preferDevice / gpu_adapter
        out.push_back(std::move(a));
    }
    return out;
}

void Video_SetFullscreen(bool on) { Window_SetFullscreen(on); }
void Video_SetWindowSize(int w, int h) { Window_SetSize(w, h); }
float Video_DisplayRefreshHz() { return Window_DisplayRefreshHz(); }
bool Video_VsyncEnabled() { return g_videoConfig.vsync; }
bool Video_AllowTearing() { return !g_videoConfig.vsync; }
