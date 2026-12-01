// A6f — ImGui → Vulkan swapchain (settings / FPS / toasts without D3D11).
#include "overlay_vk.h"
#include "overlay.h"
#include "../gx/vk/vk_device.h"
#include "../log.h"
#include "../platform/platform.h"
#include "../platform/ui.h"
#include "../config.h"

#include <imgui.h>
#include <backends/imgui_impl_vulkan.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace
{
bool s_ready = false;
VkRenderPass s_rp = VK_NULL_HANDLE;
std::vector<VkFramebuffer> s_fbs;
std::vector<VkImageView> s_fbViews; // owned copies of swapchain views we create
uint32_t s_fbW = 0, s_fbH = 0;

PFN_vkVoidFunction Loader(const char* name, void*)
{
    if (!name) return nullptr;
    if (PFN_vkVoidFunction f = Vk_GetDeviceProc(name)) return f;
    return Vk_GetInstanceProc(name);
}

void DestroyFramebuffers()
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return;
    auto destroyFb = (PFN_vkDestroyFramebuffer)Vk_GetDeviceProc("vkDestroyFramebuffer");
    auto destroyView = (PFN_vkDestroyImageView)Vk_GetDeviceProc("vkDestroyImageView");
    for (auto fb : s_fbs)
        if (fb && destroyFb) destroyFb(dev, fb, nullptr);
    for (auto v : s_fbViews)
        if (v && destroyView) destroyView(dev, v, nullptr);
    s_fbs.clear();
    s_fbViews.clear();
    s_fbW = s_fbH = 0;
}

bool CreateFramebuffers()
{
    DestroyFramebuffers();
    VkDevice dev = Vk_GetDevice();
    if (!dev || !s_rp) return false;
    auto createView = (PFN_vkCreateImageView)Vk_GetDeviceProc("vkCreateImageView");
    auto createFb = (PFN_vkCreateFramebuffer)Vk_GetDeviceProc("vkCreateFramebuffer");
    if (!createView || !createFb) return false;

    const uint32_t n = Vk_GetSwapchainImageCount();
    const VkExtent2D ext = Vk_GetSwapchainExtent();
    s_fbs.resize(n);
    s_fbViews.resize(n);
    for (uint32_t i = 0; i < n; i++)
    {
        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = Vk_GetSwapchainImage(i);
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = Vk_GetSwapchainFormat();
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.layerCount = 1;
        if (createView(dev, &vi, nullptr, &s_fbViews[i]) != VK_SUCCESS) return false;
        VkFramebufferCreateInfo fi{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = s_rp;
        fi.attachmentCount = 1;
        fi.pAttachments = &s_fbViews[i];
        fi.width = ext.width;
        fi.height = ext.height;
        fi.layers = 1;
        if (createFb(dev, &fi, nullptr, &s_fbs[i]) != VK_SUCCESS) return false;
    }
    s_fbW = ext.width;
    s_fbH = ext.height;
    ImGui_ImplVulkan_SetMinImageCount(std::max(2u, n));
    return true;
}

bool CreateRenderPass()
{
    VkDevice dev = Vk_GetDevice();
    auto createRp = (PFN_vkCreateRenderPass)Vk_GetDeviceProc("vkCreateRenderPass");
    if (!dev || !createRp) return false;
    VkAttachmentDescription color{};
    color.format = Vk_GetSwapchainFormat();
    color.samples = VK_SAMPLE_COUNT_1_BIT;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; // keep XFB blit
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    color.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    VkAttachmentReference ref{};
    ref.attachment = 0;
    ref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.srcAccessMask = 0;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo ci{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    ci.attachmentCount = 1;
    ci.pAttachments = &color;
    ci.subpassCount = 1;
    ci.pSubpasses = &sub;
    ci.dependencyCount = 1;
    ci.pDependencies = &dep;
    return createRp(dev, &ci, nullptr, &s_rp) == VK_SUCCESS;
}
} // namespace

bool OverlayVk_Init(void* window)
{
    if (s_ready) return true;
    if (!Vk_IsReady()) return false;
    if (!ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_1, Loader, nullptr))
    {
        LOG_ERROR("overlay vk: ImGui_ImplVulkan_LoadFunctions failed");
        return false;
    }
    if (!CreateRenderPass())
    {
        LOG_ERROR("overlay vk: render pass failed");
        return false;
    }

    ImGui_ImplVulkan_InitInfo init{};
    init.ApiVersion = VK_API_VERSION_1_1;
    init.Instance = Vk_GetInstance();
    init.PhysicalDevice = Vk_GetPhysicalDevice();
    init.Device = Vk_GetDevice();
    init.QueueFamily = Vk_GetGraphicsQueueFamily();
    init.Queue = Vk_GetGraphicsQueue();
    init.DescriptorPoolSize = 64;
    init.MinImageCount = std::max(2u, Vk_GetSwapchainImageCount());
    init.ImageCount = std::max(init.MinImageCount, Vk_GetSwapchainImageCount());
    init.PipelineInfoMain.RenderPass = s_rp;
    init.PipelineInfoMain.Subpass = 0;
    init.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init.UseDynamicRendering = false;
    if (!ImGui_ImplVulkan_Init(&init))
    {
        LOG_ERROR("overlay vk: ImGui_ImplVulkan_Init failed");
        return false;
    }
    if (!CreateFramebuffers())
    {
        LOG_ERROR("overlay vk: framebuffers failed");
        ImGui_ImplVulkan_Shutdown();
        return false;
    }
    Vk_SetSwapchainRecreateHook(OverlayVk_OnSwapchainRecreate);
    // Platform backend + ImGui context are created by Overlay_InitVulkan before this.
    (void)window;
    s_ready = true;
    LOG_INFO("overlay vk: ImGui → Vulkan swapchain ready");
    return true;
}

void OverlayVk_Shutdown()
{
    if (!s_ready && !s_rp) return;
    if (Vk_GetDevice())
    {
        auto wait = (PFN_vkDeviceWaitIdle)Vk_GetDeviceProc("vkDeviceWaitIdle");
        if (wait) wait(Vk_GetDevice());
    }
    DestroyFramebuffers();
    if (s_ready) ImGui_ImplVulkan_Shutdown();
    if (s_rp && Vk_GetDevice())
    {
        auto destroyRp = (PFN_vkDestroyRenderPass)Vk_GetDeviceProc("vkDestroyRenderPass");
        if (destroyRp) destroyRp(Vk_GetDevice(), s_rp, nullptr);
    }
    s_rp = VK_NULL_HANDLE;
    s_ready = false;
    Vk_SetSwapchainRecreateHook(nullptr);
}

bool OverlayVk_Ready() { return s_ready; }

void OverlayVk_OnSwapchainRecreate()
{
    if (!s_ready) return;
    if (!CreateFramebuffers())
        LOG_WARN("overlay vk: framebuffer recreate failed");
}

bool OverlayVk_Record(VkCommandBuffer cmd, uint32_t imageIndex, float w, float h)
{
    if (!s_ready || !cmd) return false;
    if (imageIndex >= s_fbs.size() || !s_fbs[imageIndex]) return false;

    // A7x: present path transitions blit → COLOR_ATTACHMENT (opaque-alpha pass) before
    // calling us. Keep a defensive barrier that accepts either TRANSFER_DST or COLOR_ATTACHMENT.
    auto barrier = (PFN_vkCmdPipelineBarrier)Vk_GetDeviceProc("vkCmdPipelineBarrier");
    auto beginRp = (PFN_vkCmdBeginRenderPass)Vk_GetDeviceProc("vkCmdBeginRenderPass");
    auto endRp = (PFN_vkCmdEndRenderPass)Vk_GetDeviceProc("vkCmdEndRenderPass");
    if (!barrier || !beginRp || !endRp) return false;

    VkImageMemoryBarrier imb{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    imb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    imb.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    // GENERAL is a safe "don't know" old layout when present may have left COLOR_ATTACHMENT.
    imb.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    imb.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    imb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    imb.image = Vk_GetSwapchainImage(imageIndex);
    imb.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    imb.subresourceRange.levelCount = 1;
    imb.subresourceRange.layerCount = 1;
    barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &imb);

    Overlay_BuildFrame(w, h);
    ImDrawData* dd = ImGui::GetDrawData();
    VkRenderPassBeginInfo rpbi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = s_rp;
    rpbi.framebuffer = s_fbs[imageIndex];
    rpbi.renderArea.extent.width = s_fbW;
    rpbi.renderArea.extent.height = s_fbH;
    beginRp(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    if (dd && dd->CmdLists.Size > 0)
        ImGui_ImplVulkan_RenderDrawData(dd, cmd);
    endRp(cmd);
    return true;
}
