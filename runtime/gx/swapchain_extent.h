#pragma once
// A7w — choose a Vulkan swapchain extent from WSI capabilities + host drawable size.
#include <algorithm>
#include <cstdint>

struct ScrSwapchainExtent
{
    uint32_t width = 0;
    uint32_t height = 0;
};

// capsCurrentW/H: VkSurfaceCapabilitiesKHR::currentExtent
//   (UINT32_MAX,UINT32_MAX) = app chooses; (0,0) = surface not configured yet (common on Wayland).
// clientW/H: Window_ClientSize pixels (≤0 = unknown).
inline ScrSwapchainExtent Scr_ChooseSwapchainExtent(uint32_t capsCurrentW, uint32_t capsCurrentH,
                                                    uint32_t minW, uint32_t minH, uint32_t maxW, uint32_t maxH,
                                                    int clientW, int clientH)
{
    ScrSwapchainExtent e{};
    auto clampWH = [&](uint32_t w, uint32_t h) {
        const uint32_t loW = minW ? minW : 1u;
        const uint32_t loH = minH ? minH : 1u;
        const uint32_t hiW = maxW ? maxW : (w ? w : loW);
        const uint32_t hiH = maxH ? maxH : (h ? h : loH);
        e.width = std::clamp(w < 1 ? loW : w, loW, hiW);
        e.height = std::clamp(h < 1 ? loH : h, loH, hiH);
    };

    const bool appChooses = (capsCurrentW == 0xFFFFFFFFu && capsCurrentH == 0xFFFFFFFFu);
    const bool unconfigured = (capsCurrentW == 0 && capsCurrentH == 0);
    if (appChooses || unconfigured)
    {
        const uint32_t w = clientW > 0 ? (uint32_t)clientW : 1280u;
        const uint32_t h = clientH > 0 ? (uint32_t)clientH : 720u;
        clampWH(w, h);
        return e;
    }

    // WSI published an extent — must match (Wayland / most platforms).
    clampWH(capsCurrentW, capsCurrentH);
    return e;
}

// True when the live swapchain should be rebuilt to match the host drawable.
inline bool Scr_SwapchainNeedsResize(uint32_t extentW, uint32_t extentH, int clientW, int clientH,
                                     bool windowResizedFlag)
{
    if (windowResizedFlag) return true;
    if (clientW < 1 || clientH < 1) return false; // minimized / unknown
    return extentW != (uint32_t)clientW || extentH != (uint32_t)clientH;
}
