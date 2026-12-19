#include "game_ui_assets_gpu.h"
#include "../config.h"
#include "../gx/vk/vk_device.h"
#include "../ios/disc.h"
#include "../log.h"

#include <backends/imgui_impl_vulkan.h>
#include <d3d11.h>

#include <cstring>
#include <map>
#include <memory>
#include <mutex>

namespace
{
std::mutex s_packMutex;
std::map<std::string, std::unique_ptr<GameUiPack>> s_packs;   // nullptr: failed, not retried
std::unique_ptr<GameUiCpk> s_cpk;
bool s_cpkFailed = false;

// ---- GPU textures (ImGui thread) ------------------------------------------------------------
struct VkTex
{
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
};
struct Tex
{
    ID3D11ShaderResourceView* srv = nullptr;
    VkTex vk;
    bool failed = false;
};
ID3D11Device* s_device = nullptr;
std::map<const GameUiImage*, Tex> s_tex;

enum class Renderer { None, D3D11, Vulkan };
Renderer ActiveRenderer()
{
    if (!ImGui::GetCurrentContext()) return Renderer::None;
    const char* name = ImGui::GetIO().BackendRendererName;
    if (!name) return Renderer::None;
    if (strstr(name, "dx11")) return Renderer::D3D11;
    if (strstr(name, "vulkan")) return Renderer::Vulkan;
    return Renderer::None;
}

std::string Lang(const std::string& base)
{
    if (base.find('/') != std::string::npos) return base;
    return "ui/" + base + "_" + GameUi_LanguageSuffix(g_config.language) + ".arc";
}

bool UploadD3D11(const GameUiImage& img, Tex& t)
{
    if (!s_device) return false;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = img.width;
    td.Height = img.height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_IMMUTABLE;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{ img.rgba.data(), img.width * 4, 0 };
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(s_device->CreateTexture2D(&td, &sd, &tex))) return false;
    s_device->CreateShaderResourceView(tex, nullptr, &t.srv);
    tex->Release();
    return t.srv != nullptr;
}

template <class T> T Dev(const char* name) { return (T)Vk_GetDeviceProc(name); }

void DestroyVk(VkTex& t)
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return;
    if (t.set) ImGui_ImplVulkan_RemoveTexture(t.set);
    if (t.view) Dev<PFN_vkDestroyImageView>("vkDestroyImageView")(dev, t.view, nullptr);
    if (t.image) Dev<PFN_vkDestroyImage>("vkDestroyImage")(dev, t.image, nullptr);
    if (t.memory) Dev<PFN_vkFreeMemory>("vkFreeMemory")(dev, t.memory, nullptr);
    t = {};
}

int MemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    auto props = (PFN_vkGetPhysicalDeviceMemoryProperties)Vk_GetInstanceProc("vkGetPhysicalDeviceMemoryProperties");
    if (!props) return -1;
    VkPhysicalDeviceMemoryProperties mp{};
    props(Vk_GetPhysicalDevice(), &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}

bool UploadVulkan(const GameUiImage& img, Tex& t)
{
    VkDevice dev = Vk_GetDevice();
    VkQueue queue = Vk_GetGraphicsQueue();
    if (!dev || !queue) return false;
    const VkDeviceSize bytes = (VkDeviceSize)img.width * img.height * 4;

    VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent = { img.width, img.height, 1 };
    ii.mipLevels = 1;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (Dev<PFN_vkCreateImage>("vkCreateImage")(dev, &ii, nullptr, &t.vk.image) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    Dev<PFN_vkGetImageMemoryRequirements>("vkGetImageMemoryRequirements")(dev, t.vk.image, &req);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    int type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type < 0) return false;
    ai.memoryTypeIndex = (uint32_t)type;
    auto alloc = Dev<PFN_vkAllocateMemory>("vkAllocateMemory");
    if (alloc(dev, &ai, nullptr, &t.vk.memory) != VK_SUCCESS) return false;
    Dev<PFN_vkBindImageMemory>("vkBindImageMemory")(dev, t.vk.image, t.vk.memory, 0);

    // staging buffer
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory bufMem = VK_NULL_HANDLE;
    VkCommandPool pool = VK_NULL_HANDLE;
    bool ok = false;
    auto destroyBuffer = Dev<PFN_vkDestroyBuffer>("vkDestroyBuffer");
    auto freeMemory = Dev<PFN_vkFreeMemory>("vkFreeMemory");
    do
    {
        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size = bytes;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        if (Dev<PFN_vkCreateBuffer>("vkCreateBuffer")(dev, &bi, nullptr, &buf) != VK_SUCCESS) break;
        Dev<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(dev, buf, &req);
        type = MemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (type < 0) break;
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = (uint32_t)type;
        if (alloc(dev, &ai, nullptr, &bufMem) != VK_SUCCESS) break;
        Dev<PFN_vkBindBufferMemory>("vkBindBufferMemory")(dev, buf, bufMem, 0);
        void* map = nullptr;
        if (Dev<PFN_vkMapMemory>("vkMapMemory")(dev, bufMem, 0, bytes, 0, &map) != VK_SUCCESS) break;
        memcpy(map, img.rgba.data(), (size_t)bytes);
        Dev<PFN_vkUnmapMemory>("vkUnmapMemory")(dev, bufMem);

        VkCommandPoolCreateInfo pi{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        pi.queueFamilyIndex = Vk_GetGraphicsQueueFamily();
        if (Dev<PFN_vkCreateCommandPool>("vkCreateCommandPool")(dev, &pi, nullptr, &pool) != VK_SUCCESS) break;
        VkCommandBufferAllocateInfo cai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = 1;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        if (Dev<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(dev, &cai, &cmd) != VK_SUCCESS) break;
        VkCommandBufferBeginInfo cbi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        cbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        Dev<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(cmd, &cbi);

        auto barrier = Dev<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier");
        VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = t.vk.image;
        b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy region{};
        region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.imageExtent = { img.width, img.height, 1 };
        Dev<PFN_vkCmdCopyBufferToImage>("vkCmdCopyBufferToImage")(cmd, buf, t.vk.image,
                                                                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        Dev<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(cmd);
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        if (Dev<PFN_vkQueueSubmit>("vkQueueSubmit")(queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) break;
        Dev<PFN_vkQueueWaitIdle>("vkQueueWaitIdle")(queue);
        ok = true;
    } while (false);
    if (pool) Dev<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(dev, pool, nullptr);
    if (buf) destroyBuffer(dev, buf, nullptr);
    if (bufMem) freeMemory(dev, bufMem, nullptr);
    if (!ok) return false;

    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = t.vk.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    if (Dev<PFN_vkCreateImageView>("vkCreateImageView")(dev, &vi, nullptr, &t.vk.view) != VK_SUCCESS) return false;
    t.vk.set = ImGui_ImplVulkan_AddTexture(t.vk.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return t.vk.set != VK_NULL_HANDLE;
}

void ReleaseD3D11()
{
    for (auto& [img, t] : s_tex)
        if (t.srv)
        {
            t.srv->Release();
            t.srv = nullptr;
            t.failed = false;
        }
}
}   // namespace

const GameUiPack* GameUiAssets_Pack(const std::string& base)
{
    const std::string path = Lang(base);
    std::lock_guard lk(s_packMutex);
    auto it = s_packs.find(path);
    if (it != s_packs.end()) return it->second.get();
    if (!s_cpk && !s_cpkFailed)
    {
        auto cpk = std::make_unique<GameUiCpk>();
        std::string error;
        // the game's own copy: a music mod's patched CPK only changes the audio
        if (Disc_DataDir().empty() || !cpk->Open(Disc_DataDir() + "/files/sonic2010_0.cpk", &error))
        {
            LOG_WARN("game ui: {}", error.empty() ? "no disc" : error);
            s_cpkFailed = true;
        }
        else
            s_cpk = std::move(cpk);
    }
    std::unique_ptr<GameUiPack> pack;
    if (s_cpk)
    {
        pack = std::make_unique<GameUiPack>();
        std::string error;
        if (!GameUi_LoadPack(*s_cpk, path, *pack, &error))
        {
            LOG_WARN("game ui: {}", error);
            pack.reset();
        }
        else
            LOG_INFO("game ui: loaded {} ({} projects)", path, pack->projects.size());
    }
    return (s_packs[path] = std::move(pack)).get();
}

void GameUiAssets_SetD3D11Device(ID3D11Device* device)
{
    if (device == s_device) return;
    ReleaseD3D11();
    s_device = device;
}

ImTextureID GameUiAssets_Texture(const GameUiPack* pack, std::string_view project, uint32_t index)
{
    const GameUiPack::Project* p = pack ? pack->Find(project) : nullptr;
    if (!p || index >= p->textures.size()) return ImTextureID{};
    const GameUiImage* img = &p->textures[index];
    Tex& t = s_tex[img];
    switch (ActiveRenderer())
    {
    case Renderer::D3D11:
        if (!t.srv && !t.failed && !UploadD3D11(*img, t)) t.failed = true;
        return t.srv ? (ImTextureID)(intptr_t)t.srv : ImTextureID{};
    case Renderer::Vulkan:
        if (!t.vk.set && !t.failed && !UploadVulkan(*img, t))
        {
            DestroyVk(t.vk);
            t.failed = true;
            LOG_WARN("game ui: cannot upload a {}x{} texture to Vulkan", img->width, img->height);
        }
        return t.vk.set ? (ImTextureID)(intptr_t)t.vk.set : ImTextureID{};
    default:
        return ImTextureID{};
    }
}

bool GameUiAssets_Sprite(const std::string& base, std::string_view project, std::string_view scene,
                         std::string_view cast, GameUiDrawSprite& out)
{
    const GameUiPack* pack = GameUiAssets_Pack(base);
    GameUiSprite s;
    if (!pack || !pack->Sprite(project, scene, cast, s)) return false;
    out.texture = GameUiAssets_Texture(pack, project, s.texture);
    out.uv0 = ImVec2(s.u0, s.v0);
    out.uv1 = ImVec2(s.u1, s.v1);
    out.size = ImVec2(s.width, s.height);
    return out.texture != ImTextureID{};
}

void GameUiAssets_ReleaseGpu()
{
    ReleaseD3D11();
    bool anyVk = false;
    for (auto& [img, t] : s_tex) anyVk |= t.vk.image != VK_NULL_HANDLE;
    if (anyVk) Vk_DeviceWaitIdle();
    for (auto& [img, t] : s_tex) DestroyVk(t.vk);
    s_tex.clear();
}
