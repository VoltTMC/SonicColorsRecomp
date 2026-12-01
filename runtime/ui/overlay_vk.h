#pragma once
// A6f: Dear ImGui rendering into the Vulkan swapchain (no D3D11).
#include <cstdint>

#if defined(_WIN32)
#  ifndef VK_USE_PLATFORM_WIN32_KHR
#    define VK_USE_PLATFORM_WIN32_KHR
#  endif
#endif
#include <vulkan/vulkan.h>

bool OverlayVk_Init(void* window);
void OverlayVk_Shutdown();
bool OverlayVk_Ready();
// Rebuild framebuffers / notify ImGui after Vk_RecreateSwapchain.
void OverlayVk_OnSwapchainRecreate();
// Record ImGui into the present command buffer (swapchain image already blitted).
// Leaves the image in PRESENT_SRC_KHR layout.
bool OverlayVk_Record(VkCommandBuffer cmd, uint32_t imageIndex, float w, float h);
