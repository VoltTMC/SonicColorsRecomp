// A4e TEV: GX Flush → Vulkan DrawIndexed (generated TEV shaders, 8× texture).
#include "vulkan_backend.h"
#include "device_lost_latch.h"
#include "vk_device.h"
#include "vk_spv_embed.h"
#include "vk_spv_compile.h"

#include <cstdio>

#include "../../config.h"
#include "../../log.h"
#include "../../perf.h"
#include "../../platform/platform.h"
#include "../../platform/window.h"
#include "../../ios/nand_autosave.h"
#include "../../ui/overlay.h"
#include "../../ui/overlay_vk.h"
#include "../../debug/a80_frame_health.h"
#include "../../gx/gfx_native.h"
#include "../../gx/native_render.h"
#include "../../gx/present_layout.h"
#include "../../gx/video.h"
#include "../../gx/shadergen.h"
#include "../native_draw.h"
#include "../native_pipeline.h"
#include "../native_frame.h"
#include "../native_render_target.h"
#include "../native_resource_layout.h"
#include "../native_shader_ir.h"
#include "../native_shader_parameters.h"
#include "../native_vertex_layout.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

constexpr int kEfbW = 640;
constexpr int kEfbH = 528;
constexpr int kFrames = 3;
constexpr VkDeviceSize kArenaBytesDefault = 16u * 1024u * 1024u;
constexpr VkDeviceSize kArenaBytesA5m = 32u * 1024u * 1024u; // A5m opt: larger VB/IB rings
// Effective per-slot VB/IB size (chosen at VkGx_Init from SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT).
VkDeviceSize s_arenaBytes = kArenaBytesDefault;

#define L(name) PFN_##name pfn_##name = nullptr
L(vkCreateBuffer); L(vkDestroyBuffer); L(vkGetBufferMemoryRequirements);
L(vkAllocateMemory); L(vkFreeMemory); L(vkBindBufferMemory); L(vkMapMemory); L(vkUnmapMemory);
L(vkCreateImage); L(vkDestroyImage); L(vkGetImageMemoryRequirements); L(vkBindImageMemory);
L(vkCreateImageView); L(vkDestroyImageView);
L(vkCreateSampler); L(vkDestroySampler);
L(vkCreateShaderModule); L(vkDestroyShaderModule);
L(vkCreateDescriptorSetLayout); L(vkDestroyDescriptorSetLayout);
L(vkCreatePipelineLayout); L(vkDestroyPipelineLayout);
L(vkCreateGraphicsPipelines); L(vkDestroyPipeline);
L(vkCreatePipelineCache); L(vkDestroyPipelineCache); L(vkGetPipelineCacheData);
L(vkCreateRenderPass); L(vkDestroyRenderPass);
L(vkGetPhysicalDeviceProperties);
L(vkCreateFramebuffer); L(vkDestroyFramebuffer);
L(vkCreateDescriptorPool); L(vkDestroyDescriptorPool);
L(vkAllocateDescriptorSets); L(vkUpdateDescriptorSets);
L(vkCreateCommandPool); L(vkDestroyCommandPool);
L(vkAllocateCommandBuffers); L(vkBeginCommandBuffer); L(vkEndCommandBuffer); L(vkResetCommandBuffer);
L(vkCmdBeginRenderPass); L(vkCmdEndRenderPass);
L(vkCmdBindPipeline); L(vkCmdBindVertexBuffers); L(vkCmdBindIndexBuffer);
L(vkCmdBindDescriptorSets); L(vkCmdSetViewport); L(vkCmdSetScissor);
L(vkCmdDrawIndexed); L(vkCmdClearAttachments); L(vkCmdClearColorImage);
L(vkCmdPipelineBarrier); L(vkCmdCopyBuffer); L(vkCmdCopyBufferToImage); L(vkCmdCopyImageToBuffer);
L(vkCmdCopyImage); L(vkCmdBlitImage); L(vkCmdDraw); L(vkCmdPushConstants);
L(vkCreateFence); L(vkDestroyFence); L(vkWaitForFences); L(vkGetFenceStatus); L(vkResetFences);
L(vkCreateSemaphore); L(vkDestroySemaphore);
L(vkCreateQueryPool); L(vkDestroyQueryPool); L(vkCmdWriteTimestamp); L(vkGetQueryPoolResults); L(vkCmdResetQueryPool);
L(vkResetDescriptorPool);
L(vkGetPhysicalDeviceMemoryProperties);
#undef L

template <typename T>
static T LoadDev(const char* n)
{
    return reinterpret_cast<T>(Vk_GetDeviceProc(n));
}
template <typename T>
static T LoadInst(const char* n)
{
    return reinterpret_cast<T>(Vk_GetInstanceProc(n));
}

static bool LoadFns()
{
#define LD(name) pfn_##name = LoadDev<PFN_##name>(#name); if (!pfn_##name) { LOG_ERROR("vulkan gx: missing {}", #name); return false; }
    LD(vkCreateBuffer); LD(vkDestroyBuffer); LD(vkGetBufferMemoryRequirements);
    LD(vkAllocateMemory); LD(vkFreeMemory); LD(vkBindBufferMemory); LD(vkMapMemory); LD(vkUnmapMemory);
    LD(vkCreateImage); LD(vkDestroyImage); LD(vkGetImageMemoryRequirements); LD(vkBindImageMemory);
    LD(vkCreateImageView); LD(vkDestroyImageView);
    LD(vkCreateSampler); LD(vkDestroySampler);
    LD(vkCreateShaderModule); LD(vkDestroyShaderModule);
    LD(vkCreateDescriptorSetLayout); LD(vkDestroyDescriptorSetLayout);
    LD(vkCreatePipelineLayout); LD(vkDestroyPipelineLayout);
    LD(vkCreateGraphicsPipelines); LD(vkDestroyPipeline);
    LD(vkCreatePipelineCache); LD(vkDestroyPipelineCache); LD(vkGetPipelineCacheData);
    LD(vkCreateRenderPass); LD(vkDestroyRenderPass);
    LD(vkCreateFramebuffer); LD(vkDestroyFramebuffer);
    LD(vkCreateDescriptorPool); LD(vkDestroyDescriptorPool);
    LD(vkAllocateDescriptorSets); LD(vkUpdateDescriptorSets);
    LD(vkCreateCommandPool); LD(vkDestroyCommandPool);
    LD(vkAllocateCommandBuffers); LD(vkBeginCommandBuffer); LD(vkEndCommandBuffer); LD(vkResetCommandBuffer);
    LD(vkCmdBeginRenderPass); LD(vkCmdEndRenderPass);
    LD(vkCmdBindPipeline); LD(vkCmdBindVertexBuffers); LD(vkCmdBindIndexBuffer);
    LD(vkCmdBindDescriptorSets); LD(vkCmdSetViewport); LD(vkCmdSetScissor);
    LD(vkCmdDrawIndexed); LD(vkCmdClearAttachments); LD(vkCmdClearColorImage);
    LD(vkCmdPipelineBarrier); LD(vkCmdCopyBuffer); LD(vkCmdCopyBufferToImage); LD(vkCmdCopyImageToBuffer);
    LD(vkCmdCopyImage); LD(vkCmdBlitImage); LD(vkCmdDraw); LD(vkCmdPushConstants);
    LD(vkCreateFence); LD(vkDestroyFence); LD(vkWaitForFences); LD(vkResetFences);
    pfn_vkGetFenceStatus = LoadDev<PFN_vkGetFenceStatus>("vkGetFenceStatus");
    LD(vkCreateSemaphore); LD(vkDestroySemaphore);
    LD(vkCreateQueryPool); LD(vkDestroyQueryPool); LD(vkCmdWriteTimestamp); LD(vkGetQueryPoolResults);
    LD(vkCmdResetQueryPool);
    LD(vkResetDescriptorPool);
#undef LD
    pfn_vkGetPhysicalDeviceMemoryProperties =
        LoadInst<PFN_vkGetPhysicalDeviceMemoryProperties>("vkGetPhysicalDeviceMemoryProperties");
    if (!pfn_vkGetPhysicalDeviceMemoryProperties)
    {
        LOG_ERROR("vulkan gx: missing vkGetPhysicalDeviceMemoryProperties");
        return false;
    }
    pfn_vkGetPhysicalDeviceProperties =
        LoadInst<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties");
    if (!pfn_vkGetPhysicalDeviceProperties)
    {
        LOG_ERROR("vulkan gx: missing vkGetPhysicalDeviceProperties");
        return false;
    }
    return true;
}

struct Buf
{
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct Img
{
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    uint32_t w = 0, h = 0;
};

// A7k: pipeline cache key is the sealed NativePipeline::Description (no GX BP packing).
using PipeKey = NativePipeline::Description;
struct PipeKeyHash
{
    size_t operator()(const PipeKey& k) const { return (size_t)NativePipeline::Hash(k); }
};

static VkFormat HostFormatToVk(NativeVertex::HostFormat f)
{
    switch (f)
    {
    case NativeVertex::HostFormat::F32x3: return VK_FORMAT_R32G32B32_SFLOAT;
    case NativeVertex::HostFormat::F32x2: return VK_FORMAT_R32G32_SFLOAT;
    case NativeVertex::HostFormat::Unorm8x4: return VK_FORMAT_R8G8B8A8_UNORM;
    case NativeVertex::HostFormat::U32x3: return VK_FORMAT_R32G32B32_UINT;
    }
    return VK_FORMAT_UNDEFINED;
}

// A88/A89: map sealed NativePipeline blend/depth/cull enums — no GX tables here.
static VkCullModeFlags NativeCullModeToVk(NativePipeline::CullMode c)
{
    switch (c)
    {
    case NativePipeline::CullMode::Front: return VK_CULL_MODE_FRONT_BIT;
    case NativePipeline::CullMode::Back: return VK_CULL_MODE_BACK_BIT;
    case NativePipeline::CullMode::None:
    default: return VK_CULL_MODE_NONE;
    }
}

static VkBlendFactor NativeBlendFactorToVk(NativePipeline::BlendFactor f)
{
    using BF = NativePipeline::BlendFactor;
    switch (f)
    {
    case BF::Zero: return VK_BLEND_FACTOR_ZERO;
    case BF::One: return VK_BLEND_FACTOR_ONE;
    case BF::SrcColor: return VK_BLEND_FACTOR_SRC_COLOR;
    case BF::OneMinusSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BF::DstColor: return VK_BLEND_FACTOR_DST_COLOR;
    case BF::OneMinusDstColor: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case BF::SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
    case BF::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BF::DstAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
    case BF::OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    }
    return VK_BLEND_FACTOR_ZERO;
}

static VkCompareOp NativeCompareOpToVk(NativePipeline::CompareOp cmp)
{
    static const VkCompareOp kOps[8] = {
        VK_COMPARE_OP_NEVER,            VK_COMPARE_OP_LESS,           VK_COMPARE_OP_EQUAL,
        VK_COMPARE_OP_LESS_OR_EQUAL,    VK_COMPARE_OP_GREATER,        VK_COMPARE_OP_NOT_EQUAL,
        VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS,
    };
    return kOps[(uint8_t)cmp & 7];
}


struct FrameSlot
{
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    Buf vb{}, ib{};
    VkDeviceSize vbPos = 0, ibPos = 0;
    bool recording = false;
    bool inEfbPass = false;
};

struct TexCacheEntry
{
    Img img{};
    uint64_t key = 0;
    uint64_t hash = 0; // A5q: guest content (+ TLUT) fingerprint; 0 = unset
    uint32_t w = 0, h = 0;
    uint64_t generation = 0; // A7q: bumped on replace; stale view detection
};

// Deferred destroy of replaced RAM textures (may still be referenced by in-flight CBs).
std::vector<Img> s_texRetire;
uint64_t s_texImageGeneration = 0; // A7q monotonic publish counter

std::mutex s_mu;
bool s_active = false;
int s_scale = 1;
uint32_t s_efbW = 640, s_efbH = 528;
uint64_t s_efbGeneration = 0; // A7s: bumped on primary EFB create/replace
VkGxStats s_stats{};

VkRenderPass s_efbPass = VK_NULL_HANDLE;
VkFramebuffer s_efbFb = VK_NULL_HANDLE;
Img s_efbColor{}, s_efbDepth{};
VkSampler s_sampNearest = VK_NULL_HANDLE;
VkSampler s_sampLinear = VK_NULL_HANDLE;

VkShaderModule s_blitVs = VK_NULL_HANDLE, s_blitFs = VK_NULL_HANDLE;
// A7x: after XFB blit, force swapchain alpha=1 (GX EFB alpha is often 0). Without this,
// Wayland compositors that ignore/mishandle OPAQUE composite alpha blend the game away
// and leave only the ImGui overlay — the “640×480 inset on a black fullscreen” symptom.
VkShaderModule s_opaqueVs = VK_NULL_HANDLE, s_opaqueFs = VK_NULL_HANDLE;
VkPipeline s_opaquePipe = VK_NULL_HANDLE;
VkPipelineLayout s_opaqueLayout = VK_NULL_HANDLE;
VkRenderPass s_opaquePass = VK_NULL_HANDLE;
std::vector<VkImageView> s_opaqueViews;
std::vector<VkFramebuffer> s_opaqueFbs;
uint32_t s_opaqueFbW = 0, s_opaqueFbH = 0;
VkFormat s_opaqueFbFmt = VK_FORMAT_UNDEFINED;
uint64_t s_opaqueSwapchainGen = 0;
std::unordered_map<uint64_t, VkShaderModule> s_vsModuleCache;
std::unordered_map<uint64_t, VkShaderModule> s_fsModuleCache;
std::unordered_map<uint32_t, VkSampler> s_samplerCache;
VkDescriptorSetLayout s_dsl = VK_NULL_HANDLE;
const NativeResource::Layout* s_a7pDslLayout = nullptr; // host layout that produced s_dsl
VkPipelineLayout s_pipeLayout = VK_NULL_HANDLE;
VkDescriptorPool s_descPool = VK_NULL_HANDLE;
std::vector<VkDescriptorSet> s_frameDescSets;
uint32_t s_descCursor = 0;

Buf s_xfBuf{}, s_vsUbo{}, s_psUbo{}, s_dynUbo{};
VkDeviceSize s_dynUboPos = 0;
// A4g: versioned XF SSBO ring — a single live XF buffer is overwritten while prior
// draws in the same CB still reference it (TR1 skeletal/env → vertex explosion).
// A4n: GPU-visible payload matches D3D (0x680 floats). Slot stride stays 16 KiB so
// SCR_A4N_XF_FULL=1 can still memcpy the legacy 0x1000-float footprint for A/B tests.
constexpr uint32_t kXfFloatCount = 0x680u;
constexpr VkDeviceSize kXfPayloadBytes = (VkDeviceSize)kXfFloatCount * sizeof(float);
constexpr VkDeviceSize kXfSlotBytes = 0x1000u * sizeof(float); // 16 KiB stride
constexpr VkDeviceSize kXfRingBytesDefault = 16u * 1024u * 1024u; // pre-A123
constexpr VkDeviceSize kXfRingBytesA123 = 64u * 1024u * 1024u;    // A123: absorb TR outdoor XF churn
VkDeviceSize s_xfRingBytes = kXfRingBytesDefault;
VkDeviceSize s_xfRingPos = 0;
VkDeviceSize s_xfBindOffset = 0;
Buf s_staging{}; // texture uploads
VkDeviceSize s_stagingPos = 0;
Img s_whiteTex{};
std::unordered_map<uint64_t, TexCacheEntry> s_texCache;

VkCommandPool s_pool = VK_NULL_HANDLE;
FrameSlot s_frames[kFrames];
int s_frameIdx = 0;
// A5q: fence has been submitted since last ResetFences (safe to wait in WaitAllFrameFences).
bool s_frameFenceSubmitted[kFrames]{};
bool s_xfUploaded = false;
bool s_deviceLost = false;
// Slot of the newest draw-CB submit. Its fence covers every earlier submit on the queue.
int s_lastSubmittedSlot = -1;
// Set by VkGx_ResetSamplers (settings UI, which runs inside PresentXfb with s_mu held).
// PresentXfb destroys the cached samplers once no draw CB can still use them.
std::atomic<bool> s_samplerResetPending{ false };
// A147: last raster targets, dumped once on the first device-loss.
struct A147CopyRec
{
    uint32_t rw, rh, sx, sy, sw, sh, half;
    uint64_t serial;
};
static A147CopyRec s_a147Copies[16]{};
static uint32_t s_a147CopyN = 0;
static float s_a147VpX = 0, s_a147VpY = 0, s_a147VpW = 0, s_a147VpH = 0;
static int s_a147ScX = 0, s_a147ScY = 0, s_a147ScW = 0, s_a147ScH = 0;
static float s_a147MaxRight = 0, s_a147MaxBottom = 0;
static uint32_t s_a147VpOver = 0, s_a147ScOver = 0;
VkCommandBuffer s_presentCmd = VK_NULL_HANDLE;
// A135: previous Present's CB is still in flight until WaitLastSubmit (entry or forced end).
bool s_presentCbInFlight = false;
// A4m: draw-flush → present GPU dependency (avoids a separate CPU WaitForFences on the draw fence).
VkSemaphore s_efbReadySem = VK_NULL_HANDLE;
bool s_efbReadySemPending = false; // signaled by draw flush, must be waited by present
// XF content dedup within the current arena lifetime.
uint64_t s_xfLastHash = 0;
VkDeviceSize s_xfLastOff = 0;
uint32_t s_xfLastBytes = 0;
uint64_t s_xfLastGen = 0; // A5n: generation recorded for last uploaded/reused slot
VkDeviceSize s_xfPrevBindOff = ~0ull; // A5n: prior draw bind offset (redundant-bind skip)
VkGxLastDrawInfo s_lastDraw{}; // A5q DRAW_DUMP snapshot
// A5n: CPU shadow of last uploaded payload — exact compares must not read the
// host-visible XF ring while the GPU may be sampling it (avoids read/read contention).
alignas(16) uint8_t s_xfLastCpu[kXfSlotBytes]{};
// A4n: descriptor reuse for (XF offset + 8× image/sampler); VS/PS via dynamic UBO offsets.
// A125: when XF is STORAGE_BUFFER_DYNAMIC, xfOff is bind-time only — key ignores it.
struct DescCacheKey
{
    VkDeviceSize xfOff = 0;
    VkImageView views[8]{};
    VkSampler samps[8]{};
    bool operator==(const DescCacheKey& o) const
    {
        if (xfOff != o.xfOff) return false;
        for (int i = 0; i < 8; i++)
            if (views[i] != o.views[i] || samps[i] != o.samps[i]) return false;
        return true;
    }
};
struct DescCacheKeyHash
{
    size_t operator()(const DescCacheKey& k) const
    {
        size_t h = (size_t)k.xfOff * 1315423911u;
        for (int i = 0; i < 8; i++)
        {
            h ^= (size_t)(uintptr_t)k.views[i] + 0x9e3779b9 + (h << 6) + (h >> 2);
            h ^= (size_t)(uintptr_t)k.samps[i] + 0x9e3779b9 + (h << 6) + (h >> 2);
        }
        return h;
    }
};
std::unordered_map<DescCacheKey, VkDescriptorSet, DescCacheKeyHash> s_descCache;
bool s_useDynUbo = true; // A4n default; SCR_A4N_DESC_CACHE=0 disables reuse (still dynamic UBO)
// A5l: sticky last-draw descriptor / pipe / viewport / scissor within the current
// recording CB only (not A4n map cache). InvalidateStickyDesc on every new CB begin.
struct StickyDesc
{
    bool valid = false;
    DescCacheKey key{};
    VkDescriptorSet set = VK_NULL_HANDLE;
    // A125: [xf, vs, ps] when dynamic XF SSBO; else [vs, ps] in [0],[1].
    uint32_t dynOffs[3]{};
    NativeShader::Parameters params{};
    NativeResource::Bindings bindings{};
    // A128: sealed paramGeneration for full sticky under A120 (no hash / no 1KiB copy).
    uint64_t paramGeneration = 0;
};
StickyDesc s_stickyDesc{};
uint64_t s_a7pLayoutOk = 0;
uint64_t s_a7pBindUse = 0;
int s_drawOpt = -1; // SCR_A5L_VULKAN_DRAW_OPT
// A81 diagnostic: sub-features of A5l (default on when A5l on). Set to 0 to isolate.
int s_a5lStickyDesc = -1; // SCR_A81_A5L_STICKY_DESC
int s_a5lBindSkip = -1;   // SCR_A81_A5L_BIND_SKIP
int s_vkExecOpt = -1;     // SCR_A119_VK_EXEC_OPT
int s_vkDescOpt = -1;     // SCR_A120_VK_DESCRIPTOR_OPT
int s_vkTexOpt = -1;      // SCR_A121_VK_TEXTURE_OPT
int s_xfDynSsbo = -1;     // SCR_A125_XF_DYNAMIC_SSBO
int s_descParamGenSticky = -1; // SCR_A128_DESC_PARAM_GEN_STICKY
int s_a136EarlySubmit = -1;    // SCR_A136_EARLY_DRAW_SUBMIT
int s_a139NestedDrawOpt = -1;  // SCR_A139_NESTED_DRAW_OPT — default early chunk 128
int s_geomOnlyDraw = -1;       // SCR_A163_GEOM_ONLY_DRAW
int s_xfGenSkip = -1;          // SCR_A164_XF_GEN_SKIP
uint32_t s_a136EarlyChunk = 512;
uint32_t s_drawsInCb = 0;
// A163: last successful draw's sealed IR pointers (CB-local; cleared with sticky).
const NativeShader::Program* s_a163LastShader = nullptr;
const NativePipeline::Description* s_a163LastPipeline = nullptr;
NativeShader::IrHashCache s_irHashCache{};
// A121: CB-local sticky image-view + sampler per texmap (skips texCache/sampler map find).
struct StickyTexSlot
{
    bool valid = false;
    uint64_t key = 0;
    uint64_t contentHash = 0;
    uint32_t sampKey = 0;
    float minLod = 0, maxLod = 0;
    VkImageView view = VK_NULL_HANDLE;
    VkSampler samp = VK_NULL_HANDLE;
};
StickyTexSlot s_stickyTex[8]{};
int s_geomStreamOpt = -1; // SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT
int s_xfUploadOpt = -1; // SCR_A5N_VULKAN_XF_UPLOAD_OPT
int s_xfDirtyPatchOpt = -1; // SCR_A130_XF_DIRTY_PATCH
int s_xfRingOpt = -1;   // SCR_A123_XF_RING
int s_shaderPipeOpt = -1; // SCR_A5O_VULKAN_SHADER_PIPE_OPT
int s_geomCopyOpt = -1; // SCR_A5O_VULKAN_GEOMETRY_COPY_OPT
int s_geomMemcpyOpt = -1; // SCR_A131_GEOM_MEMCPY
int s_geomBaseBindOpt = -1; // SCR_A132_GEOM_BASE_BIND
int s_shaderLookupOpt = -1; // SCR_A5P_VULKAN_SHADER_LOOKUP_OPT
int s_pipelineCacheOpt = -1; // SCR_A5P_VULKAN_PIPELINE_CACHE_OPT
// A5o: sticky last shader modules / pipeline within the current recording CB.
uint64_t s_stickyVsHash = 0, s_stickyPsHash = 0;
VkShaderModule s_stickyVsMod = VK_NULL_HANDLE, s_stickyFsMod = VK_NULL_HANDLE;
bool s_stickyShValid = false;
PipeKey s_stickyPipeKey{};
VkPipeline s_stickyPipeObj = VK_NULL_HANDLE;
bool s_stickyPipeValid = false;
// A5p: last-key (device-lifetime) + bounded last-N hash fast paths.
constexpr int kLastShSlots = 4;
constexpr int kLastPipeSlots = 4;
// A87: sticky/last shader identity is NativeShader IR hash pair (not VSKey/PSKey).
uint64_t s_lastVsHash = 0, s_lastPsHash = 0;
VkShaderModule s_lastVsMod = VK_NULL_HANDLE, s_lastFsMod = VK_NULL_HANDLE;
bool s_lastShKeyValid = false;
struct LastShSlot
{
    uint64_t vsH = 0, psH = 0;
    VkShaderModule vs = VK_NULL_HANDLE, fs = VK_NULL_HANDLE;
    bool valid = false;
};
LastShSlot s_lastShSlots[kLastShSlots]{};
uint32_t s_lastShCursor = 0;
struct LastPipeSlot
{
    PipeKey key{};
    VkPipeline pipe = VK_NULL_HANDLE;
    bool valid = false;
};
LastPipeSlot s_lastPipeSlots[kLastPipeSlots]{};
uint32_t s_lastPipeCursor = 0;
VkPipelineCache s_pipelineCache = VK_NULL_HANDLE;
bool s_pipelineCacheDirty = false;
// A5l: skip redundant bind cmds within the same CB.
VkPipeline s_boundPipe = VK_NULL_HANDLE;
// A175: skip vkCmdBindDescriptorSets when set + dynamic offsets match last bind in CB.
VkDescriptorSet s_boundDescSet = VK_NULL_HANDLE;
uint32_t s_boundDynOffs[3]{};
uint32_t s_boundDynN = 0;
bool s_haveBoundVp = false;
VkViewport s_boundVp{};
bool s_haveBoundSc = false;
// A132: VB/IB bound at buffer base; per-draw offsets via DrawIndexed.
VkBuffer s_boundVbBuf = VK_NULL_HANDLE;
VkBuffer s_boundIbBuf = VK_NULL_HANDLE;
VkIndexType s_boundIbType = VK_INDEX_TYPE_UINT32;
bool s_geomBaseBound = false;
VkRect2D s_boundSc{};
// A4m GPU timestamp queries (opt-in SCR_A4M_GPU_TS=1).
constexpr uint32_t kTsQueries = 256; // pairs of begin/end
VkQueryPool s_tsPool = VK_NULL_HANDLE;
float s_tsPeriodNs = 0.f;
uint64_t s_tsValidMask = ~0ull;
uint32_t s_tsCursor = 0;     // next free query index
uint32_t s_tsPending = 0;    // queries written since last resolve
int s_gpuTs = 0;             // 0 off, 1 on
bool s_tsNeedReset = true;

std::unordered_map<PipeKey, VkPipeline, PipeKeyHash> s_pipes;
VkPipeline s_blitPipe = VK_NULL_HANDLE;
VkRenderPass s_blitPass = VK_NULL_HANDLE; // unused — blit via barrier+blit
VkDescriptorSetLayout s_blitDsl = VK_NULL_HANDLE;
VkPipelineLayout s_blitLayout = VK_NULL_HANDLE;
VkDescriptorPool s_blitPool = VK_NULL_HANDLE;
VkDescriptorSet s_blitSet = VK_NULL_HANDLE;

// A4f: EFB→texture util copy + cache
struct CopyUtilUbo
{
    float rect[4];
    float uv[4];
    float color[4];
    float params[4];
    int32_t iparams[4];
};

struct EfbCopyCacheEntry
{
    Img img{};
    VkFramebuffer fb = VK_NULL_HANDLE;
    uint32_t w = 0, h = 0;   // scaled (GPU)
    uint32_t tw = 0, th = 0; // native GX texel dims
    uint64_t genId = 0;
    // D3D TexEntry parity: invalidate when guest RAM at destAddr changes.
    uint64_t ramHash = 0;
    uint32_t ramSize = 0;
    uint32_t hashedFrame = ~0u;
};

static uint64_t Hash64Bytes(const void* data, size_t n, uint64_t seed = 0x9E3779B97F4A7C15ull)
{
    const uint8_t* p = (const uint8_t*)data;
    const uint64_t M = 0x9FB21C651E98DF25ull;
    uint64_t h0 = seed ^ (n * 0xff51afd7ed558ccdull), h1 = h0 ^ 0x2545F4914F6CDD1Dull,
             h2 = h0 ^ 0x632BE59BD9B4E019ull, h3 = h0 ^ 0x85EBCA77C2B2AE63ull;
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
    {
        uint64_t v0, v1, v2, v3;
        memcpy(&v0, p + i, 8);
        memcpy(&v1, p + i + 8, 8);
        memcpy(&v2, p + i + 16, 8);
        memcpy(&v3, p + i + 24, 8);
        h0 = (h0 ^ v0) * M;
        h0 ^= h0 >> 29;
        h1 = (h1 ^ v1) * M;
        h1 ^= h1 >> 29;
        h2 = (h2 ^ v2) * M;
        h2 ^= h2 >> 29;
        h3 = (h3 ^ v3) * M;
        h3 ^= h3 >> 29;
    }
    uint64_t h = h0 ^ (h1 * 3) ^ (h2 * 5) ^ (h3 * 7);
    for (; i + 8 <= n; i += 8)
    {
        uint64_t v;
        memcpy(&v, p + i, 8);
        h = (h ^ v) * M;
        h ^= h >> 29;
    }
    for (; i < n; i++)
    {
        h = (h ^ p[i]) * M;
        h ^= h >> 29;
    }
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    return h;
}

VkShaderModule s_copyVs = VK_NULL_HANDLE, s_copyFs = VK_NULL_HANDLE;
VkRenderPass s_copyPass = VK_NULL_HANDLE;
VkPipeline s_copyPipe = VK_NULL_HANDLE;
VkPipelineLayout s_copyLayout = VK_NULL_HANDLE;
VkDescriptorSetLayout s_copyDsl = VK_NULL_HANDLE;
VkDescriptorPool s_copyPool = VK_NULL_HANDLE;
VkDescriptorSet s_copySet = VK_NULL_HANDLE;
Img s_efbColorSnap{}, s_efbDepthSnap{};
std::unordered_map<uint32_t, EfbCopyCacheEntry> s_efbCopyCache;
std::vector<EfbCopyCacheEntry> s_efbCopyRetire; // destroyed after next GPU wait
uint64_t s_efbCopyGen = 1;
// A4l: bound inline copies per CB so we never reintroduce A4h's unbounded full-EFB TDR.
// Soft-flush submits+waits once when the budget trips (still far fewer waits than per-copy sync).
uint32_t s_inlineCopiesSinceSubmit = 0;
uint64_t s_inlineCopyPixelsSinceSubmit = 0;
constexpr uint32_t kMaxInlineCopiesPerCb = 256;
// Bound transfer work per CB. A4h TDR was thousands of full-EFB blits; 64 full-EFB
// equivalents (region snaps) has been stable on RTX 3080 in A4l benches.
constexpr uint64_t kMaxInlineCopyPixelsPerCb = 640ull * 528ull * 64ull;

static uint64_t MonoNs()
{
    using clock = std::chrono::steady_clock;
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now().time_since_epoch()).count();
}

static void ResetInlineCopyBudget()
{
    s_inlineCopiesSinceSubmit = 0;
    s_inlineCopyPixelsSinceSubmit = 0;
}

static int EnvFlag(const char* name)
{
    const char* e = std::getenv(name);
    return (e && e[0] && e[0] != '0') ? 1 : 0;
}

// Kind ring parallel to timestamp pairs: 0=efb, 1=present
uint8_t s_tsKind[kTsQueries / 2]{};
uint32_t s_tsPairCount = 0;

static void ResolveGpuTimestamps()
{
    if (!s_gpuTs || !s_tsPool || s_tsPending == 0) return;
    uint64_t raw[kTsQueries];
    const VkResult r = pfn_vkGetQueryPoolResults(Vk_GetDevice(), s_tsPool, 0, s_tsPending, sizeof(raw), raw,
                                                 sizeof(uint64_t), VK_QUERY_RESULT_64_BIT);
    // Not ready yet: keep the queries. Resetting here would drop them and, if called
    // from the deferred present path, would require an extra fence wait to read them.
    if (r != VK_SUCCESS) return;
    {
        const uint32_t pairs = s_tsPending / 2;
        for (uint32_t p = 0; p < pairs && p < s_tsPairCount; p++)
        {
            const uint64_t a = raw[p * 2] & (uint64_t)s_tsValidMask;
            const uint64_t b = raw[p * 2 + 1] & (uint64_t)s_tsValidMask;
            if (b < a) continue;
            const uint64_t ns = (uint64_t)((double)(b - a) * (double)s_tsPeriodNs);
            if (s_tsKind[p] == 1)
            {
                s_stats.gpuPresentNs += ns;
                s_stats.gpuPresentSamples++;
            }
            else if (s_tsKind[p] == 2)
            {
                s_stats.gpuDrawNs += ns;
                s_stats.gpuDrawSamples++;
            }
            else
            {
                s_stats.gpuEfbCopyNs += ns;
                s_stats.gpuEfbCopySamples++;
            }
        }
    }
    s_tsPending = 0;
    s_tsCursor = 0;
    s_tsPairCount = 0;
    s_tsNeedReset = true;
}

static int TsBegin(VkCommandBuffer cmd, uint8_t kind)
{
    if (!s_gpuTs || !s_tsPool) return -1;
    if (s_tsCursor + 2 > kTsQueries) return -1;
    if (s_tsNeedReset)
    {
        pfn_vkCmdResetQueryPool(cmd, s_tsPool, 0, kTsQueries);
        s_tsNeedReset = false;
    }
    const uint32_t q = s_tsCursor;
    pfn_vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s_tsPool, q);
    s_tsCursor = q + 2;
    s_tsPending = s_tsCursor;
    if (s_tsPairCount < kTsQueries / 2) s_tsKind[s_tsPairCount++] = kind;
    return (int)q;
}

static void TsEnd(VkCommandBuffer cmd, int beginQ)
{
    if (beginQ < 0 || !s_tsPool) return;
    pfn_vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s_tsPool, (uint32_t)beginQ + 1);
}

// Kind 2 brackets a draw/EFB command buffer. Resolved on the fence that buffer
// already waits for; no extra queue idle.
static int s_openCbTs = -1;
static void OpenCbTimestamp(VkCommandBuffer cmd)
{
    s_openCbTs = TsBegin(cmd, 2);
}
static void CloseCbTimestamp(VkCommandBuffer cmd)
{
    if (s_openCbTs < 0) return;
    TsEnd(cmd, s_openCbTs);
    s_openCbTs = -1;
}

std::unordered_map<std::string, uint32_t> s_unsupCounts;

static const char* kCopyVertGlsl = R"(#version 450
layout(location = 0) out vec2 vUV;
layout(push_constant) uniform PC {
    vec4 rect;
    vec4 uv;
    vec4 color;
    vec4 params;
    ivec4 iparams;
} u;
void main() {
    vec2 t = vec2(float(gl_VertexIndex & 1), float(gl_VertexIndex >> 1));
    float x = mix(u.rect.x, u.rect.z, t.x);
    float y = mix(u.rect.y, u.rect.w, t.y);
    gl_Position = vec4(x, y, u.params.x, 1.0);
    vUV = mix(u.uv.xy, u.uv.zw, t);
}
)";

static const char* kCopyFragGlsl = R"(#version 450
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D src;
layout(set = 0, binding = 1) uniform sampler2D srcDepth;
layout(push_constant) uniform PC {
    vec4 rect;
    vec4 uv;
    vec4 color;
    vec4 params;
    ivec4 iparams;
} u;
void main() {
    vec4 c;
    if (u.iparams.z != 0) {
        float d = texture(srcDepth, vUV).r;
        // Depth is gx_z / 2^24 (the D3D11 copy and the shaders' depth divide by 16777216).
        uint z = min(uint(clamp(d, 0.0, 1.0) * 16777216.0), 16777215u);
        float h = float((z >> 16) & 0xFFu) / 255.0;
        float m = float((z >> 8) & 0xFFu) / 255.0;
        float l = float(z & 0xFFu) / 255.0;
        c = vec4(h, m, l, h);
        switch (u.iparams.x) {
        case 0: case 1: case 8: c = vec4(h); break;
        case 9: c = vec4(m); break;
        case 10: c = vec4(l); break;
        case 3: c = vec4(m, m, m, h); break;
        case 11: case 12: c = vec4(m, l, l, m); break;
        default: c = vec4(h, m, l, 1.0); break;
        }
        outColor = c;
        return;
    }
    int n = int(u.color.x);
    if (n > 1) {
        // color.x is the native box in internal-resolution texels. Same rule as
        // the D3D copy shader. params.zw = one native pixel, params.y = scale.
        float s = max(u.params.y, 1.0);
        vec2 texel = u.params.zw / s;
        vec2 start = vUV - texel * (float(n) * 0.5) + texel * 0.5;
        vec4 acc = vec4(0.0);
        for (int y = 0; y < 16; y++) {
            if (y >= n) break;
            for (int x = 0; x < 16; x++) {
                if (x >= n) break;
                acc += textureLod(src, start + texel * vec2(x, y), 0.0);
            }
        }
        c = acc / float(n * n);
    } else {
        c = texture(src, vUV);
    }
    if (u.iparams.y != 0) {
        float y = dot(c.rgb, vec3(0.257, 0.504, 0.098)) + 16.0 / 255.0;
        c.rgb = vec3(y);
    }
    switch (u.iparams.x) {
    case 0: case 1: c = vec4(c.r); break;
    case 2: case 3: c = vec4(c.r, c.r, c.r, c.a); break;
    case 4: c.a = 1.0; break;
    case 7: c = vec4(c.a); break;
    case 8: c = vec4(c.r); break;
    case 9: c = vec4(c.g); break;
    case 10: c = vec4(c.b); break;
    case 11: c = vec4(c.r, c.r, c.r, c.g); break;
    case 12: c = vec4(c.g, c.g, c.g, c.b); break;
    default: break;
    }
    outColor = c;
}
)";

static uint32_t EfbCopyKey(uint32_t ea)
{
    if (!ea) return 0;
    const uint32_t hi = ea >> 28;
    if (hi == 0x8 || hi == 0x9 || hi == 0xC || hi == 0xD)
        return ea;
    return 0x80000000u | (ea & 0x1FFFFFFFu);
}

static void DestroyImg(Img& im);

static void DestroyEfbCopyEntry(EfbCopyCacheEntry& e)
{
    VkDevice dev = Vk_GetDevice();
    if (dev && e.fb)
        pfn_vkDestroyFramebuffer(dev, e.fb, nullptr);
    e.fb = VK_NULL_HANDLE;
    DestroyImg(e.img);
    e = {};
}

static void InvalidateStickyTex()
{
    for (auto& s : s_stickyTex) s = {};
}

static void InvalidateStickyDesc()
{
    s_stickyDesc = {};
    InvalidateStickyTex();
    s_boundPipe = VK_NULL_HANDLE;
    s_boundDescSet = VK_NULL_HANDLE;
    s_boundDynN = 0;
    s_haveBoundVp = false;
    s_haveBoundSc = false;
    s_boundVbBuf = VK_NULL_HANDLE;
    s_boundIbBuf = VK_NULL_HANDLE;
    s_geomBaseBound = false;
    s_xfPrevBindOff = ~0ull; // A5n: bind-reuse counter is per recording CB
    s_stickyShValid = false;
    s_stickyVsMod = VK_NULL_HANDLE;
    s_stickyFsMod = VK_NULL_HANDLE;
    s_stickyPipeValid = false;
    s_stickyPipeObj = VK_NULL_HANDLE;
    s_a163LastShader = nullptr;
    s_a163LastPipeline = nullptr;
}

static bool DrawOptEnabled()
{
    if (s_drawOpt < 0)
    {
        const char* e = std::getenv("SCR_A5L_VULKAN_DRAW_OPT");
        s_drawOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_drawOpt)
            LOG_INFO("A5l: VULKAN_DRAW_OPT=1 — sticky in-CB desc reuse + bind skip");
    }
    return s_drawOpt != 0;
}

static bool GeomOnlyDrawEnabled()
{
    if (s_geomOnlyDraw < 0)
    {
        const char* e = std::getenv("SCR_A163_GEOM_ONLY_DRAW");
        s_geomOnlyDraw = (e && e[0] == '0') ? 0 : 1;
        if (s_geomOnlyDraw)
            LOG_INFO("A163: GEOM_ONLY_DRAW=1 (default) — skip sh/tex/pipe resolve when CB sticky "
                     "hot for same Program*/Pipeline* (set SCR_A163_GEOM_ONLY_DRAW=0 to disable)");
    }
    return s_geomOnlyDraw != 0;
}

static bool XfGenSkipEnabled()
{
    if (s_xfGenSkip < 0)
    {
        const char* e = std::getenv("SCR_A164_XF_GEN_SKIP");
        s_xfGenSkip = (e && e[0] == '0') ? 0 : 1;
        if (s_xfGenSkip)
            LOG_INFO("A164: XF_GEN_SKIP=1 (default) — skip XF ring upload when xfGeneration "
                     "already matches last GPU slot (set SCR_A164_XF_GEN_SKIP=0 to disable)");
    }
    return s_xfGenSkip != 0;
}

static bool VkExecOptEnabled()
{
    if (s_vkExecOpt < 0)
    {
        const char* e = std::getenv("SCR_A119_VK_EXEC_OPT");
        s_vkExecOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_vkExecOpt)
            LOG_INFO("A119: VK_EXEC_OPT=1 (default) — skip FNV IR hash when interned Program* unchanged");
    }
    return s_vkExecOpt != 0;
}

static bool VkDescriptorOptEnabled()
{
    if (s_vkDescOpt < 0)
    {
        const char* e = std::getenv("SCR_A120_VK_DESCRIPTOR_OPT");
        s_vkDescOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_vkDescOpt)
            LOG_INFO("A120: VK_DESCRIPTOR_OPT=1 (default) — bulk dynUbo serialize + skip "
                     "sticky params/bindings refresh (partial set reuse retained)");
    }
    return s_vkDescOpt != 0;
}

static bool VkTextureOptEnabled()
{
    if (s_vkTexOpt < 0)
    {
        const char* e = std::getenv("SCR_A121_VK_TEXTURE_OPT");
        s_vkTexOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_vkTexOpt)
            LOG_INFO("A121: VK_TEXTURE_OPT=1 (default) — CB-local sticky image-view+sampler "
                     "reuse (key+contentHash+samp; EFB always resolved)");
    }
    return s_vkTexOpt != 0;
}

// A125: XF SSBO as STORAGE_BUFFER_DYNAMIC — bind-time slot offset; DescCacheKey ignores xfOff
// so sticky/partial set reuse survives consecutive XF uploads (views/samps stable).
static bool XfDynamicSsboEnabled()
{
    if (s_xfDynSsbo < 0)
    {
        const char* e = std::getenv("SCR_A125_XF_DYNAMIC_SSBO");
        s_xfDynSsbo = (e && e[0] == '0') ? 0 : 1;
        if (s_xfDynSsbo)
            LOG_INFO("A125: XF_DYNAMIC_SSBO=1 (default) — STORAGE_BUFFER_DYNAMIC XF + "
                     "DescCacheKey without xfOff (set SCR_A125_XF_DYNAMIC_SSBO=0 to disable)");
        else
            LOG_INFO("A125: XF_DYNAMIC_SSBO=0 — static XF SSBO offset in descriptor");
    }
    return s_xfDynSsbo != 0;
}

// A128: full sticky via sealed paramGeneration (cheap; no A127 hash tax).
static bool DescParamGenStickyEnabled()
{
    if (s_descParamGenSticky < 0)
    {
        const char* e = std::getenv("SCR_A128_DESC_PARAM_GEN_STICKY");
        s_descParamGenSticky = (e && e[0] == '0') ? 0 : 1;
        if (s_descParamGenSticky)
            LOG_INFO("A128: DESC_PARAM_GEN_STICKY=1 (default) — full sticky via paramGeneration "
                     "(set SCR_A128_DESC_PARAM_GEN_STICKY=0 to disable)");
    }
    return s_descParamGenSticky != 0;
}

// A81: when A5l is on, sticky descriptor reuse can be disabled independently.
static bool A5lStickyDescEnabled()
{
    if (!DrawOptEnabled()) return false;
    if (s_a5lStickyDesc < 0)
    {
        const char* e = std::getenv("SCR_A81_A5L_STICKY_DESC");
        s_a5lStickyDesc = (e && e[0] == '0') ? 0 : 1;
        if (!s_a5lStickyDesc)
            LOG_INFO("A81: A5L_STICKY_DESC=0 — descriptor sticky disabled (bind skip may remain)");
    }
    return s_a5lStickyDesc != 0;
}

// A81: when A5l is on, pipe/viewport/scissor bind-skip can be disabled independently.
static bool A5lBindSkipEnabled()
{
    if (!DrawOptEnabled()) return false;
    if (s_a5lBindSkip < 0)
    {
        const char* e = std::getenv("SCR_A81_A5L_BIND_SKIP");
        s_a5lBindSkip = (e && e[0] == '0') ? 0 : 1;
        if (!s_a5lBindSkip)
            LOG_INFO("A81: A5L_BIND_SKIP=0 — pipe/vp/scissor skip disabled (desc sticky may remain)");
    }
    return s_a5lBindSkip != 0;
}

static bool GeomStreamOptEnabled()
{
    if (s_geomStreamOpt < 0)
    {
        const char* e = std::getenv("SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT");
        s_geomStreamOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_geomStreamOpt)
            LOG_INFO("A5m: GEOMETRY_STREAM_OPT=1 — geom-only mid-frame reclaim + {} MiB rings",
                     (unsigned)(kArenaBytesA5m / (1024u * 1024u)));
    }
    return s_geomStreamOpt != 0;
}

static bool XfUploadOptEnabled()
{
    if (s_xfUploadOpt < 0)
    {
        const char* e = std::getenv("SCR_A5N_VULKAN_XF_UPLOAD_OPT");
        s_xfUploadOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_xfUploadOpt)
            LOG_INFO("A5n: XF_UPLOAD_OPT=1 — dirty-range fast-reject + full exact memcmp; no hot-path hash");
    }
    return s_xfUploadOpt != 0;
}

static bool NestedDrawOptEnabled()
{
    if (s_a139NestedDrawOpt < 0)
    {
        const char* e = std::getenv("SCR_A139_NESTED_DRAW_OPT");
        s_a139NestedDrawOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_a139NestedDrawOpt)
            LOG_INFO("A139: NESTED_DRAW_OPT=1 (default) — A136 early-submit chunk 256 (was 512) so "
                     "final A124 fence finishes earlier during nestDecode "
                     "(set SCR_A139_NESTED_DRAW_OPT=0 for chunk 512; SCR_A136_EARLY_DRAW_CHUNK overrides)");
        else
            LOG_INFO("A139: NESTED_DRAW_OPT=0 — A136 early-submit chunk stays 512 (unless CHUNK env set)");
    }
    return s_a139NestedDrawOpt != 0;
}

static bool EarlyDrawSubmitEnabled()
{
    if (s_a136EarlySubmit < 0)
    {
        const char* e = std::getenv("SCR_A136_EARLY_DRAW_SUBMIT");
        s_a136EarlySubmit = !(e && e[0] == '0') ? 1 : 0;
        // A139: default chunk 256 when nested-draw opt is on — more GPU/CPU overlap so the
        // Present A124 join waits less. Explicit SCR_A136_EARLY_DRAW_CHUNK always wins.
        // (128 cut drawFlush further but unique_xfb regressed from QueueSubmit tax.)
        const char* c = std::getenv("SCR_A136_EARLY_DRAW_CHUNK");
        if (c && c[0])
        {
            const int v = atoi(c);
            if (v >= 64) s_a136EarlyChunk = (uint32_t)v;
        }
        else if (NestedDrawOptEnabled())
            s_a136EarlyChunk = 256;
        if (s_a136EarlySubmit)
            LOG_INFO("A136: EARLY_DRAW_SUBMIT=1 (default) — non-blocking mid-frame draw submit "
                     "every {} draws (set SCR_A136_EARLY_DRAW_SUBMIT=0 to disable)",
                     s_a136EarlyChunk);
        else
            LOG_INFO("A136: EARLY_DRAW_SUBMIT=0 — mid-frame draw submit disabled");
    }
    return s_a136EarlySubmit != 0;
}

static bool XfDirtyPatchEnabled()
{
    // A130 shadow patch removed: it could desync the dedup shadow from the GPU slot when a
    // batch was dropped before upload. Always reports off; SCR_A130_XF_DIRTY_PATCH is ignored.
    s_xfDirtyPatchOpt = 0;
    return false;
}

static bool XfRingOptEnabled()
{
    if (s_xfRingOpt < 0)
    {
        const char* e = std::getenv("SCR_A123_XF_RING");
        s_xfRingOpt = (e && e[0] == '0') ? 0 : 1;
        s_xfRingBytes = s_xfRingOpt ? kXfRingBytesA123 : kXfRingBytesDefault;
        if (s_xfRingOpt)
            LOG_INFO("A123: XF_RING=1 (default) — {} MiB XF SSBO ring (was {} MiB); reduces outdoor flushXf waits",
                     (unsigned)(kXfRingBytesA123 / (1024u * 1024u)),
                     (unsigned)(kXfRingBytesDefault / (1024u * 1024u)));
    }
    return s_xfRingOpt != 0;
}

static VkDeviceSize XfRingBytes()
{
    (void)XfRingOptEnabled();
    return s_xfRingBytes;
}

static bool ShaderPipeOptEnabled()
{
    if (s_shaderPipeOpt < 0)
    {
        const char* e = std::getenv("SCR_A5O_VULKAN_SHADER_PIPE_OPT");
        s_shaderPipeOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_shaderPipeOpt)
            LOG_INFO("A5o: SHADER_PIPE_OPT=1 — single key-hash + sticky in-CB module/pipeline reuse");
    }
    return s_shaderPipeOpt != 0;
}

static bool GeomCopyOptEnabled()
{
    if (s_geomCopyOpt < 0)
    {
        const char* e = std::getenv("SCR_A5O_VULKAN_GEOMETRY_COPY_OPT");
        s_geomCopyOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_geomCopyOpt)
            LOG_INFO("A5o: GEOMETRY_COPY_OPT=1 — word-oriented VB/IB ring copies for large payloads");
    }
    return s_geomCopyOpt != 0;
}

static bool GeomMemcpyEnabled()
{
    if (s_geomMemcpyOpt < 0)
    {
        const char* e = std::getenv("SCR_A131_GEOM_MEMCPY");
        s_geomMemcpyOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_geomMemcpyOpt)
            LOG_INFO("A131: GEOM_MEMCPY=1 (default) — libc memcpy for VB/IB uploads (A5o staged loop via =0)");
    }
    return s_geomMemcpyOpt != 0;
}

static bool GeomBaseBindEnabled()
{
    if (s_geomBaseBindOpt < 0)
    {
        const char* e = std::getenv("SCR_A132_GEOM_BASE_BIND");
        s_geomBaseBindOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_geomBaseBindOpt)
            LOG_INFO("A132: GEOM_BASE_BIND=1 (default) — bind VB/IB at buffer base; DrawIndexed carries offsets");
    }
    return s_geomBaseBindOpt != 0;
}

static bool ShaderLookupOptEnabled()
{
    if (s_shaderLookupOpt < 0)
    {
        const char* e = std::getenv("SCR_A5P_VULKAN_SHADER_LOOKUP_OPT");
        s_shaderLookupOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_shaderLookupOpt)
            LOG_INFO("A5p: SHADER_LOOKUP_OPT=1 — last-key memcmp (skip hash) + 4-slot last-hash fast path");
    }
    return s_shaderLookupOpt != 0;
}

static bool PipelineCacheOptEnabled()
{
    if (s_pipelineCacheOpt < 0)
    {
        const char* e = std::getenv("SCR_A5P_VULKAN_PIPELINE_CACHE_OPT");
        s_pipelineCacheOpt = (e && e[0] == '0') ? 0 : 1;
        if (s_pipelineCacheOpt)
            LOG_INFO("A5p: PIPELINE_CACHE_OPT=1 — persistent VkPipelineCache (device UUID validated)");
    }
    return s_pipelineCacheOpt != 0;
}

static void ClearLastLookupCaches()
{
    s_lastShKeyValid = false;
    s_lastVsMod = s_lastFsMod = VK_NULL_HANDLE;
    s_lastVsHash = s_lastPsHash = 0;
    for (auto& s : s_lastShSlots) s = {};
    s_lastShCursor = 0;
    for (auto& s : s_lastPipeSlots) s = {};
    s_lastPipeCursor = 0;
}

static void RememberLastShaders(uint64_t vsH, uint64_t psH, VkShaderModule vsMod, VkShaderModule fsMod)
{
    s_lastVsHash = vsH;
    s_lastPsHash = psH;
    s_lastVsMod = vsMod;
    s_lastFsMod = fsMod;
    s_lastShKeyValid = true;
    for (auto& s : s_lastShSlots)
    {
        if (s.valid && s.vsH == vsH && s.psH == psH)
        {
            s.vs = vsMod;
            s.fs = fsMod;
            return;
        }
    }
    LastShSlot& slot = s_lastShSlots[s_lastShCursor % kLastShSlots];
    slot.vsH = vsH;
    slot.psH = psH;
    slot.vs = vsMod;
    slot.fs = fsMod;
    slot.valid = true;
    s_lastShCursor++;
}

static bool FindLastShadersByHash(uint64_t vsH, uint64_t psH, VkShaderModule& vsMod, VkShaderModule& fsMod)
{
    for (auto& s : s_lastShSlots)
    {
        if (s.valid && s.vsH == vsH && s.psH == psH && s.vs && s.fs)
        {
            vsMod = s.vs;
            fsMod = s.fs;
            return true;
        }
    }
    return false;
}

static void RememberLastPipe(const PipeKey& key, VkPipeline pipe)
{
    if (!pipe) return;
    for (auto& s : s_lastPipeSlots)
    {
        if (s.valid && s.key == key)
        {
            s.pipe = pipe;
            return;
        }
    }
    LastPipeSlot& slot = s_lastPipeSlots[s_lastPipeCursor % kLastPipeSlots];
    slot.key = key;
    slot.pipe = pipe;
    slot.valid = true;
    s_lastPipeCursor++;
}

static bool FindLastPipe(const PipeKey& key, VkPipeline& pipe)
{
    for (auto& s : s_lastPipeSlots)
    {
        if (s.valid && s.key == key && s.pipe)
        {
            pipe = s.pipe;
            return true;
        }
    }
    return false;
}

// A5p on-disk wrapper around VkPipelineCache data (never trust blob without device match).
#pragma pack(push, 1)
struct ScrPipeCacheFileHdr
{
    char magic[8]; // "SCRVKPC\0"
    uint32_t version;
    uint32_t vendorId;
    uint32_t deviceId;
    uint32_t driverVersion;
    uint8_t pipelineCacheUUID[VK_UUID_SIZE];
    uint8_t deviceUUID[VK_UUID_SIZE];
    uint64_t dataSize;
};
#pragma pack(pop)
static_assert(sizeof(ScrPipeCacheFileHdr) == 8 + 4 * 4 + VK_UUID_SIZE * 2 + 8, "pipe cache hdr layout");

// A125 bumps version: DSL XF binding STORAGE_BUFFER → STORAGE_BUFFER_DYNAMIC.
constexpr uint32_t kScrPipeCacheVersion = 2;

static std::filesystem::path PipelineCachePath()
{
    return Platform_UserDir() / "shadercache_vk" / "pipeline_cache.bin";
}

static bool FillDeviceIdent(ScrPipeCacheFileHdr& hdr, VkPhysicalDeviceProperties& props)
{
    std::memset(&hdr, 0, sizeof(hdr));
    std::memcpy(hdr.magic, "SCRVKPC", 7);
    hdr.version = kScrPipeCacheVersion;
    pfn_vkGetPhysicalDeviceProperties(Vk_GetPhysicalDevice(), &props);
    hdr.vendorId = props.vendorID;
    hdr.deviceId = props.deviceID;
    hdr.driverVersion = props.driverVersion;
    std::memcpy(hdr.pipelineCacheUUID, props.pipelineCacheUUID, VK_UUID_SIZE);
    std::memcpy(hdr.deviceUUID, props.pipelineCacheUUID, VK_UUID_SIZE); // deviceUUID not in Vk 1.0 props
    // Prefer VkPhysicalDeviceIDProperties when available via same UUID field used by drivers.
    return true;
}

static bool DeviceIdentMatches(const ScrPipeCacheFileHdr& hdr, const ScrPipeCacheFileHdr& cur)
{
    return hdr.version == cur.version && hdr.vendorId == cur.vendorId && hdr.deviceId == cur.deviceId &&
           hdr.driverVersion == cur.driverVersion &&
           std::memcmp(hdr.pipelineCacheUUID, cur.pipelineCacheUUID, VK_UUID_SIZE) == 0 &&
           std::memcmp(hdr.deviceUUID, cur.deviceUUID, VK_UUID_SIZE) == 0;
}

static void InitPipelineCacheLocked()
{
    s_pipelineCache = VK_NULL_HANDLE;
    s_pipelineCacheDirty = false;
    if (!PipelineCacheOptEnabled()) return;

    VkPhysicalDeviceProperties props{};
    ScrPipeCacheFileHdr cur{};
    FillDeviceIdent(cur, props);

    std::vector<uint8_t> initial;
    bool haveInitial = false;
    const char* reset = std::getenv("SCR_A5P_VULKAN_PIPELINE_CACHE_RESET");
    const bool doReset = reset && reset[0] == '1';
    if (doReset)
    {
        std::error_code ec;
        std::filesystem::remove(PipelineCachePath(), ec);
        LOG_INFO("A5p: pipeline cache reset (removed on-disk blob)");
    }
    else
    {
        const uint64_t t0 = MonoNs();
        std::ifstream in(PipelineCachePath(), std::ios::binary);
        if (in)
        {
            ScrPipeCacheFileHdr fileHdr{};
            in.read(reinterpret_cast<char*>(&fileHdr), sizeof(fileHdr));
            if (in && std::memcmp(fileHdr.magic, "SCRVKPC", 7) == 0 && fileHdr.dataSize > 0 &&
                fileHdr.dataSize < (64ull << 20) && DeviceIdentMatches(fileHdr, cur))
            {
                initial.resize((size_t)fileHdr.dataSize);
                in.read(reinterpret_cast<char*>(initial.data()), (std::streamsize)fileHdr.dataSize);
                if (in && (size_t)in.gcount() == initial.size())
                {
                    // Vulkan cache header (if present) must match device UUID.
                    if (initial.size() >= sizeof(VkPipelineCacheHeaderVersionOne))
                    {
                        VkPipelineCacheHeaderVersionOne vh{};
                        std::memcpy(&vh, initial.data(), sizeof(vh));
                        if (vh.headerSize >= sizeof(VkPipelineCacheHeaderVersionOne) &&
                            vh.headerVersion == VK_PIPELINE_CACHE_HEADER_VERSION_ONE &&
                            vh.vendorID == cur.vendorId && vh.deviceID == cur.deviceId &&
                            std::memcmp(vh.pipelineCacheUUID, cur.pipelineCacheUUID, VK_UUID_SIZE) == 0)
                        {
                            haveInitial = true;
                            s_stats.pipeCacheBytesLoaded = initial.size();
                            s_stats.pipeCacheAccepted++;
                        }
                        else
                        {
                            LOG_WARN("A5p: pipeline cache Vulkan header mismatch; starting empty");
                            s_stats.pipeCacheRejected++;
                        }
                    }
                    else
                    {
                        LOG_WARN("A5p: pipeline cache truncated Vulkan header; starting empty");
                        s_stats.pipeCacheRejected++;
                    }
                }
                else
                {
                    LOG_WARN("A5p: pipeline cache truncated payload; starting empty");
                    s_stats.pipeCacheRejected++;
                }
            }
            else if (in)
            {
                LOG_WARN("A5p: pipeline cache incompatible or corrupt; starting empty");
                s_stats.pipeCacheRejected++;
            }
        }
        else
        {
            // First-run absence is not a rejection of corrupt data.
            LOG_INFO("A5p: no on-disk pipeline cache (first run or cleared)");
        }
        s_stats.pipeCacheLoadNs += MonoNs() - t0;
    }

    VkPipelineCacheCreateInfo ci{ VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
    if (haveInitial)
    {
        ci.initialDataSize = initial.size();
        ci.pInitialData = initial.data();
    }
    if (pfn_vkCreatePipelineCache(Vk_GetDevice(), &ci, nullptr, &s_pipelineCache) != VK_SUCCESS)
    {
        LOG_WARN("A5p: vkCreatePipelineCache failed; continuing without cache");
        s_pipelineCache = VK_NULL_HANDLE;
        s_stats.pipeCacheRejected++;
        return;
    }
    LOG_INFO("A5p: VkPipelineCache ready (seeded={} bytesLoaded={})", haveInitial ? 1 : 0,
             (unsigned)s_stats.pipeCacheBytesLoaded);
}

static void SavePipelineCacheLocked()
{
    if (!s_pipelineCache || !PipelineCacheOptEnabled()) return;
    if (!s_pipelineCacheDirty) return;

    const uint64_t t0 = MonoNs();
    size_t sz = 0;
    if (pfn_vkGetPipelineCacheData(Vk_GetDevice(), s_pipelineCache, &sz, nullptr) != VK_SUCCESS || sz == 0)
    {
        s_stats.pipeCacheSaveNs += MonoNs() - t0;
        return;
    }
    // Bound disk writes (avoid multi-hundred-MB dumps mid-session).
    constexpr size_t kMaxSave = 32u * 1024u * 1024u;
    if (sz > kMaxSave)
    {
        LOG_WARN("A5p: pipeline cache data {} MiB exceeds save bound; skip persist",
                 (unsigned)(sz / (1024u * 1024u)));
        s_stats.pipeCacheSaveNs += MonoNs() - t0;
        return;
    }
    std::vector<uint8_t> data(sz);
    if (pfn_vkGetPipelineCacheData(Vk_GetDevice(), s_pipelineCache, &sz, data.data()) != VK_SUCCESS)
    {
        s_stats.pipeCacheSaveNs += MonoNs() - t0;
        return;
    }
    data.resize(sz);

    VkPhysicalDeviceProperties props{};
    ScrPipeCacheFileHdr hdr{};
    FillDeviceIdent(hdr, props);
    hdr.dataSize = data.size();

    std::error_code ec;
    const auto dir = PipelineCachePath().parent_path();
    std::filesystem::create_directories(dir, ec);
    const auto tmp = dir / "pipeline_cache.bin.tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            s_stats.pipeCacheSaveNs += MonoNs() - t0;
            return;
        }
        out.write(reinterpret_cast<const char*>(&hdr), sizeof(hdr));
        out.write(reinterpret_cast<const char*>(data.data()), (std::streamsize)data.size());
        if (!out)
        {
            s_stats.pipeCacheSaveNs += MonoNs() - t0;
            std::filesystem::remove(tmp, ec);
            return;
        }
    }
    std::filesystem::rename(tmp, PipelineCachePath(), ec);
    if (ec)
    {
        std::filesystem::remove(PipelineCachePath(), ec);
        std::filesystem::rename(tmp, PipelineCachePath(), ec);
    }
    s_stats.pipeCacheBytesSaved = data.size();
    s_stats.pipeCacheSaveNs += MonoNs() - t0;
    s_pipelineCacheDirty = false;
    LOG_INFO("A5p: saved pipeline cache ({} bytes)", (unsigned)data.size());
}

static void DestroyPipelineCacheLocked()
{
    SavePipelineCacheLocked();
    if (s_pipelineCache)
    {
        pfn_vkDestroyPipelineCache(Vk_GetDevice(), s_pipelineCache, nullptr);
        s_pipelineCache = VK_NULL_HANDLE;
    }
}

static void RetireTexImgs()
{
    const uint64_t n = s_texRetire.size();
    for (auto& im : s_texRetire)
        DestroyImg(im);
    s_texRetire.clear();
    s_stats.texRetireDestroyed += n;
}

static void MarkFrameSubmitted(const FrameSlot& fr)
{
    for (int i = 0; i < kFrames; i++)
        if (&s_frames[i] == &fr)
        {
            s_frameFenceSubmitted[i] = true;
            s_lastSubmittedSlot = i;
            return;
        }
}

// Wait for the newest draw submit. The current slot's own fence is not enough: after an
// A136 early-submit rotate the current slot is idle (old, signaled fence) while the slot
// just submitted may still be running. Same-queue order makes the newest fence cover all
// earlier draw submits. A slot that is recording again already waited its last submit.
static VkResult WaitLastDrawSubmit(uint64_t timeoutNs)
{
    const int i = s_lastSubmittedSlot;
    if (i < 0 || i >= kFrames || !s_frameFenceSubmitted[i] || s_frames[i].recording || !s_frames[i].fence)
        return VK_SUCCESS;
    if (pfn_vkGetFenceStatus && pfn_vkGetFenceStatus(Vk_GetDevice(), s_frames[i].fence) == VK_SUCCESS)
    {
        s_stats.presentFenceReady++;
        return VK_SUCCESS;
    }
    return pfn_vkWaitForFences(Vk_GetDevice(), 1, &s_frames[i].fence, VK_TRUE, timeoutNs);
}

// Destroy cached samplers after a settings change. Caller made sure no draw CB is in
// flight or recording; sticky state and cached descriptor sets still hold the old handles.
static void DestroyCachedSamplersLocked()
{
    for (auto& kv : s_samplerCache)
        if (kv.second) pfn_vkDestroySampler(Vk_GetDevice(), kv.second, nullptr);
    s_samplerCache.clear();
    s_descCache.clear();
    InvalidateStickyDesc();
}

static void EndEfbPass(FrameSlot& fr); // A136 EarlySubmitRotate

// A136: submit the current recording CB without waiting, then rotate to the next
// frame slot. Same-queue order keeps EFB writes serial; Present still joins on the
// final draw fence (A124). XF ring + descriptor pool stay alive for in-flight CBs.
// Caller holds s_mu.
static bool EarlySubmitRotate(std::string& error)
{
    FrameSlot& fr = s_frames[s_frameIdx];
    if (!fr.recording) return true;
    EndEfbPass(fr);
    if (CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd) != VK_SUCCESS)
    {
        error = "A136 early submit: EndCommandBuffer failed";
        return false;
    }
    fr.recording = false;
    InvalidateStickyDesc();
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fr.cmd;
    auto qsubmit = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit");
    Vk_NoteSubmit("early-draw", s_frameIdx, s_drawsInCb);
    const VkResult sr = qsubmit(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
    if (sr != VK_SUCCESS)
    {
        if (sr == VK_ERROR_DEVICE_LOST)
        {
            s_deviceLost = true;
            Vk_NoteDeviceLost(sr, "A136 early submit");
        }
        error = "A136 early submit: vkQueueSubmit failed (" + std::to_string((int)sr) + ")";
        return false;
    }
    MarkFrameSubmitted(fr);
    s_stats.midFrameFlushes++;
    s_stats.earlyDrawSubmit++;
    s_drawsInCb = 0;
    s_frameIdx = (s_frameIdx + 1) % kFrames;
    return true;
}

// A5q: retired VkImages may still be sampled by in-flight frame-slot CBs.
// Only wait fences that have been QueueSubmit'd since ResetFences — never wait a
// fence that EnsureFrameRecording reset while its CB is still open (deadlock).
static void WaitAllFrameFences()
{
    VkFence fs[kFrames];
    uint32_t n = 0;
    for (int i = 0; i < kFrames; i++)
    {
        if (!s_frames[i].fence || !s_frameFenceSubmitted[i]) continue;
        if (s_frames[i].recording) continue;
        fs[n++] = s_frames[i].fence;
    }
    if (n)
    {
        pfn_vkWaitForFences(Vk_GetDevice(), n, fs, VK_TRUE, UINT64_MAX);
        s_stats.retireWaitAll++;
    }
}

static void RetireEfbCopyEntries()
{
    const uint64_t n = s_efbCopyRetire.size();
    for (auto& e : s_efbCopyRetire)
        DestroyEfbCopyEntry(e);
    s_efbCopyRetire.clear();
    s_stats.efbRetireDestroyed += n;
    RetireTexImgs();
    // Any destroyed EFB/tex view invalidates cached descriptor writes that referenced it.
    // Invalidation ≠ destroy of still-queued resources — only clears lookup reuse.
    s_descCache.clear();
    InvalidateStickyDesc();
}

static uint32_t FindMemoryType(uint32_t typeBits, VkMemoryPropertyFlags props)
{
    VkPhysicalDeviceMemoryProperties mp{};
    pfn_vkGetPhysicalDeviceMemoryProperties(Vk_GetPhysicalDevice(), &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return 0;
}

static bool CreateBuf(Buf& b, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props)
{
    VkDevice dev = Vk_GetDevice();
    VkBufferCreateInfo ci{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    ci.size = size;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (pfn_vkCreateBuffer(dev, &ci, nullptr, &b.buf) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    pfn_vkGetBufferMemoryRequirements(dev, b.buf, &req);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = FindMemoryType(req.memoryTypeBits, props);
    if (pfn_vkAllocateMemory(dev, &ai, nullptr, &b.mem) != VK_SUCCESS) return false;
    pfn_vkBindBufferMemory(dev, b.buf, b.mem, 0);
    b.size = size;
    if (props & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
    {
        if (pfn_vkMapMemory(dev, b.mem, 0, size, 0, &b.mapped) != VK_SUCCESS) return false;
    }
    s_stats.bufferAllocs++;
    return true;
}

static void DestroyBuf(Buf& b)
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return;
    if (b.mapped) { pfn_vkUnmapMemory(dev, b.mem); b.mapped = nullptr; }
    if (b.buf) pfn_vkDestroyBuffer(dev, b.buf, nullptr);
    if (b.mem) pfn_vkFreeMemory(dev, b.mem, nullptr);
    b = {};
}

static bool CreateImg2D(Img& im, uint32_t w, uint32_t h, VkFormat fmt, VkImageUsageFlags usage,
                        VkImageAspectFlags aspect, uint32_t mipLevels = 1)
{
    VkDevice dev = Vk_GetDevice();
    mipLevels = std::max(1u, mipLevels);
    VkImageCreateInfo ci{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent = { w, h, 1 };
    ci.mipLevels = mipLevels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (pfn_vkCreateImage(dev, &ci, nullptr, &im.img) != VK_SUCCESS) return false;
    VkMemoryRequirements req{};
    pfn_vkGetImageMemoryRequirements(dev, im.img, &req);
    VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = FindMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (pfn_vkAllocateMemory(dev, &ai, nullptr, &im.mem) != VK_SUCCESS) return false;
    pfn_vkBindImageMemory(dev, im.img, im.mem, 0);
    VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = im.img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = mipLevels;
    vi.subresourceRange.layerCount = 1;
    if (pfn_vkCreateImageView(dev, &vi, nullptr, &im.view) != VK_SUCCESS) return false;
    im.w = w;
    im.h = h;
    return true;
}

static void DestroyImg(Img& im)
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return;
    if (im.view) pfn_vkDestroyImageView(dev, im.view, nullptr);
    if (im.img) pfn_vkDestroyImage(dev, im.img, nullptr);
    if (im.mem) pfn_vkFreeMemory(dev, im.mem, nullptr);
    im = {};
}

static VkShaderModule MakeModule(const uint32_t* words, uint32_t count)
{
    VkShaderModuleCreateInfo ci{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    ci.codeSize = (size_t)count * 4;
    ci.pCode = words;
    VkShaderModule m = VK_NULL_HANDLE;
    if (pfn_vkCreateShaderModule(Vk_GetDevice(), &ci, nullptr, &m) != VK_SUCCESS) return VK_NULL_HANDLE;
    s_stats.shaderModules++;
    return m;
}

static uint64_t HashKeyBytes(const void* p, size_t n)
{
    // FNV-1a over key bytes. A5o may call this once per draw (legacy hashed twice).
    // Word loads feed the same per-byte mixing so fingerprints match the historical loop.
    const uint8_t* b = static_cast<const uint8_t*>(p);
    uint64_t h = 14695981039346656037ull;
    const uint64_t prime = 1099511628211ull;
    size_t i = 0;
    for (; i + 8 <= n; i += 8)
    {
        uint64_t v;
        memcpy(&v, b + i, 8);
        h ^= (uint8_t)v;
        h *= prime;
        h ^= (uint8_t)(v >> 8);
        h *= prime;
        h ^= (uint8_t)(v >> 16);
        h *= prime;
        h ^= (uint8_t)(v >> 24);
        h *= prime;
        h ^= (uint8_t)(v >> 32);
        h *= prime;
        h ^= (uint8_t)(v >> 40);
        h *= prime;
        h ^= (uint8_t)(v >> 48);
        h *= prime;
        h ^= (uint8_t)(v >> 56);
        h *= prime;
    }
    for (; i < n; i++)
    {
        h ^= b[i];
        h *= prime;
    }
    return h;
}

// A131: default libc memcpy for VB/IB. A5o staged 32-byte loop retained behind
// SCR_A131_GEOM_MEMCPY=0 (with SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=1) for A/B compare only.
static void CopyGeomBytes(void* dst, const void* src, size_t n)
{
    if (GeomMemcpyEnabled() || !GeomCopyOptEnabled() || n < 256)
    {
        memcpy(dst, src, n);
        return;
    }
    auto* d = static_cast<uint8_t*>(dst);
    const auto* s = static_cast<const uint8_t*>(src);
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
    {
        uint64_t a, b, c, e;
        memcpy(&a, s + i, 8);
        memcpy(&b, s + i + 8, 8);
        memcpy(&c, s + i + 16, 8);
        memcpy(&e, s + i + 24, 8);
        memcpy(d + i, &a, 8);
        memcpy(d + i + 8, &b, 8);
        memcpy(d + i + 16, &c, 8);
        memcpy(d + i + 24, &e, 8);
    }
    if (i < n) memcpy(d + i, s + i, n - i);
}

static VkSamplerAddressMode WrapToVk(uint8_t wrap)
{
    switch (wrap & 3u)
    {
    case 0: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case 2: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

static uint32_t UserAnisotropyLevel()
{
    // Mirror D3D11 GetSampler: launcher override, only meaningful with mips + linear filters.
    int a = ::g_config.anisotropy;
    if (a < 1) a = 1;
    if (a > 16) a = 16;
    return (uint32_t)a;
}

static uint32_t SamplerCacheKey(const GfxTexBind& t)
{
    const uint32_t userAniso = UserAnisotropyLevel();
    const bool wantAniso = userAniso > 1 && t.levels > 1 && t.minLinear && t.magLinear &&
                           Vk_SamplerAnisotropyEnabled();
    const uint32_t anisoKey = wantAniso ? userAniso : 1u;
    return (uint32_t)t.wrapU | ((uint32_t)t.wrapV << 2) | ((uint32_t)t.magLinear << 4) |
           ((uint32_t)t.minLinear << 5) | ((uint32_t)t.mipFilter << 6) |
           ((uint32_t)(t.levels > 1 ? 1 : 0) << 7) | (anisoKey << 8);
}

static bool StickySamplerMatches(const StickyTexSlot& s, const GfxTexBind& t, uint32_t sampKey)
{
    return s.sampKey == sampKey && s.minLod == t.minLod && s.maxLod == t.maxLod;
}

static VkSampler GetOrCreateSampler(const GfxTexBind& t)
{
    const uint32_t key = SamplerCacheKey(t);
    auto it = s_samplerCache.find(key);
    if (it != s_samplerCache.end()) return it->second;
    const uint32_t userAniso = UserAnisotropyLevel();
    const bool wantAniso = userAniso > 1 && t.levels > 1 && t.minLinear && t.magLinear &&
                           Vk_SamplerAnisotropyEnabled();
    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = t.magLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.minFilter = t.minLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    si.addressModeU = WrapToVk(t.wrapU);
    si.addressModeV = WrapToVk(t.wrapV);
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (t.levels > 1)
    {
        // GX mip filters: nearest-mip vs linear-mip; always expose uploaded levels.
        si.mipmapMode = t.mipFilter ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.minLod = t.minLod;
        si.maxLod = t.maxLod > 0.0f ? t.maxLod : (float)(t.levels - 1);
    }
    else
    {
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.maxLod = 0.0f;
    }
    if (wantAniso)
    {
        si.anisotropyEnable = VK_TRUE;
        si.maxAnisotropy = std::min((float)userAniso, Vk_MaxSamplerAnisotropy());
    }
    VkSampler samp = VK_NULL_HANDLE;
    if (pfn_vkCreateSampler(Vk_GetDevice(), &si, nullptr, &samp) != VK_SUCCESS)
        return s_sampNearest;
    s_samplerCache[key] = samp;
    return samp;
}

static bool GxShaderFallbackAllowed()
{
    // A87 diagnostic only: sealed IR is mandatory by default.
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A87_GX_SHADER_FALLBACK");
        s = (e && e[0] == '1') ? 1 : 0;
        if (s)
            LOG_INFO("A87: GX_SHADER_FALLBACK=1 — Vulkan may FromGxKeys (diagnostic)");
        else
            LOG_INFO("A87: sealed NativeShader::Program required (default; no GX-key compile)");
        LOG_INFO("A88: native blend/depth factors required (no GX tables in Vulkan pipe setup)");
        LOG_INFO("A89: native CullMode required (no GfxCullHwMode in Vulkan pipe setup)");
        LOG_INFO("A90: SealMaterial uses MaterialSnapshot→FromMaterialSnapshot (no FromGxKeys)");
        LOG_INFO("A91: SealPipeline uses StateSnapshot (no BP/GfxCull decode in seal)");
        LOG_INFO("A92: vertex decode uses InputSnapshot (no live CP_ARRAY/XF_MATINDEX in DecodeInto)");
    }
    return s != 0;
}

static bool GetOrCreateShaderModules(const VSKey& vsKey, const PSKey& psKey, VkShaderModule& vsMod,
                                     VkShaderModule& fsMod, std::string& err, uint64_t vh, uint64_t ph,
                                     const NativeShader::Program* nativeProg)
{
    // A87: Vulkan compiles from sealed NativeShader::Program only (GX keys stay at SealMaterial).
    NativeShader::Program localProg{};
    const NativeShader::Program* prog = nativeProg;
    if (!prog)
    {
        if (!GxShaderFallbackAllowed())
        {
            err = "A87: missing sealed NativeShader::Program (no GX-key fallback)";
            return false;
        }
        if (!NativeShader::FromGxKeys(vsKey, psKey, localProg, &err))
            return false;
        prog = &localProg;
        s_stats.a87GxFallback++;
    }
    else
        s_stats.a87NativeIr++;
    {
        const uint64_t tL0 = MonoNs();
        auto it = s_vsModuleCache.find(vh);
        s_stats.shLookupNs += MonoNs() - tL0;
        if (it != s_vsModuleCache.end())
        {
            s_stats.shaderCacheHits++;
            vsMod = it->second;
        }
        else
        {
            s_stats.shaderCacheMisses++;
            const uint64_t tC0 = MonoNs();
            std::string glsl = NativeShader::GenerateVertexGlsl(prog->vs);
            std::vector<uint32_t> spv;
            if (!VkSpv_CompileGlsl(glsl, "vert", spv, err))
            {
                LOG_ERROR("vulkan gx: VS SPIR-V failed numTexGens={} numColorChans={}: {}", prog->vs.numTexGens,
                          prog->vs.numColorChans, err);
                return false;
            }
            vsMod = MakeModule(spv.data(), (uint32_t)spv.size());
            s_stats.shCompileNs += MonoNs() - tC0;
            if (!vsMod)
            {
                err = "vkCreateShaderModule (VS) failed";
                return false;
            }
            s_vsModuleCache[vh] = vsMod;
        }
    }

    {
        const uint64_t tL0 = MonoNs();
        auto it = s_fsModuleCache.find(ph);
        s_stats.shLookupNs += MonoNs() - tL0;
        if (it != s_fsModuleCache.end())
        {
            s_stats.shaderCacheHits++;
            fsMod = it->second;
        }
        else
        {
            s_stats.shaderCacheMisses++;
            const uint64_t tC0 = MonoNs();
            std::string glsl = NativeShader::GeneratePixelGlsl(prog->ps);
            std::vector<uint32_t> spv;
            if (!VkSpv_CompileGlsl(glsl, "frag", spv, err))
            {
                LOG_ERROR("vulkan gx: PS SPIR-V failed numTevStages={} numTexGens={} numIndStages={}: {}",
                          prog->ps.numTevStages, prog->ps.numTexGens, prog->ps.numIndStages, err);
                return false;
            }
            fsMod = MakeModule(spv.data(), (uint32_t)spv.size());
            s_stats.shCompileNs += MonoNs() - tC0;
            if (!fsMod)
            {
                err = "vkCreateShaderModule (FS) failed";
                return false;
            }
            s_fsModuleCache[ph] = fsMod;
        }
    }
    return true;
}

static void Barrier(VkCommandBuffer cmd, VkImage img, VkImageLayout oldL, VkImageLayout newL,
                    VkImageAspectFlags aspect, VkPipelineStageFlags srcSt, VkPipelineStageFlags dstSt,
                    VkAccessFlags srcA, VkAccessFlags dstA, uint32_t mipLevels = 1)
{
    VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = mipLevels;
    b.subresourceRange.layerCount = 1;
    b.srcAccessMask = srcA;
    b.dstAccessMask = dstA;
    pfn_vkCmdPipelineBarrier(cmd, srcSt, dstSt, 0, 0, nullptr, 0, nullptr, 1, &b);
}

static bool EnsureFrameRecording(FrameSlot& fr, std::string& error)
{
    if (fr.recording) return true;
    // A136: when recycling a slot after early submit, this wait is the only block —
    // counted separately from Present's safe-chain drawFlush.
    const uint64_t tw0 = MonoNs();
    if (pfn_vkGetFenceStatus && pfn_vkGetFenceStatus(Vk_GetDevice(), fr.fence) == VK_SUCCESS)
        s_stats.presentFenceReady++;
    else
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
    if (EarlyDrawSubmitEnabled())
        s_stats.earlyDrawRotateWaitNs += MonoNs() - tw0;
    else
        (void)tw0;
    pfn_vkResetCommandBuffer(fr.cmd, 0);
    fr.vbPos = 0;
    fr.ibPos = 0;
    s_drawsInCb = 0;
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (pfn_vkBeginCommandBuffer(fr.cmd, &bi) != VK_SUCCESS)
    {
        error = "pfn_vkBeginCommandBuffer failed";
        return false;
    }
    // Reset the fence only once Begin succeeded: a reset fence that is never submitted
    // would make the next wait on this slot block forever.
    pfn_vkResetFences(Vk_GetDevice(), 1, &fr.fence);
    s_frameFenceSubmitted[s_frameIdx] = false;
    fr.recording = true;
    OpenCbTimestamp(fr.cmd);
    fr.inEfbPass = false;
    // A81: A5l sticky pipe/viewport/scissor/desc are per recording CB. Present flush,
    // SaveEfbBmp, and other EndCommandBuffer paths must not let bind-skip assume state
    // from a previous CB (Vulkan dynamic state and bindings do not carry over).
    InvalidateStickyDesc();
    return true;
}

static void ResetFrameDescriptors();

static bool BeginEfbPass(FrameSlot& fr, bool clear, const float* clearCol, float clearDepth)
{
    if (fr.inEfbPass) return true;
    VkClearValue cvs[2]{};
    if (clearCol)
    {
        cvs[0].color.float32[0] = clearCol[0];
        cvs[0].color.float32[1] = clearCol[1];
        cvs[0].color.float32[2] = clearCol[2];
        cvs[0].color.float32[3] = clearCol[3];
    }
    cvs[1].depthStencil.depth = clearDepth;
    VkRenderPassBeginInfo rp{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rp.renderPass = s_efbPass;
    rp.framebuffer = s_efbFb;
    rp.renderArea.extent = { s_efbW, s_efbH };
    // Use secondary clear via attachments when requested; pass loadOp is LOAD for continue.
    // We created two render pass variants? Simpler: always LOAD, use CmdClearAttachments for clears.
    rp.clearValueCount = 0;
    rp.pClearValues = nullptr;
    (void)clear;
    (void)cvs;
    pfn_vkCmdBeginRenderPass(fr.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    fr.inEfbPass = true;
    return true;
}

static void EndEfbPass(FrameSlot& fr)
{
    if (!fr.inEfbPass) return;
    pfn_vkCmdEndRenderPass(fr.cmd);
    fr.inEfbPass = false;
}

// A7t: backend binding of exact host AttachmentRef → Img (no primary-EFB discovery).
struct AttBackendBind
{
    uint64_t imageId = 0;
    uint64_t generation = 0;
    Img* img = nullptr;
    uint32_t w = 0;
    uint32_t h = 0;
};
AttBackendBind s_attColorBind{};
AttBackendBind s_attDepthBind{};

static void BindAttachmentBackend(const NativeRenderTarget::AttachmentRef& ref, Img* img, bool color)
{
    AttBackendBind& b = color ? s_attColorBind : s_attDepthBind;
    b = {};
    b.imageId = ref.imageId;
    b.generation = ref.generation;
    b.img = img;
    b.w = ref.width;
    b.h = ref.height;
}

static void ClearAttachmentBackendBinds()
{
    s_attColorBind = {};
    s_attDepthBind = {};
}

// Resolve sealed target attachments by exact (imageId, generation). Never discovers
// a globally selected primary EFB and never reads g_gx.
static bool ResolveSealedTargetAttachments(const NativeRenderTarget::Target* t, const char* what,
                                           Img*& outColor, Img*& outDepth, std::string& error)
{
    outColor = nullptr;
    outDepth = nullptr;
    if (!t || !t->sealed || t->schemaVersion != 1)
    {
        error = std::string("vulkan: ") + what + " missing sealed render target";
        return false;
    }
    if (!t->color.used || !t->color.acquired)
    {
        error = std::string("vulkan: ") + what + " colour attachment not retained";
        return false;
    }
    // Exact host-table + backend-bind match (stale gen → fail; no silent reuse).
    NativeRenderTarget::AttachmentRef live{};
    if (!NativeRenderTarget::LookupAttachment(t->color, &live, &error))
    {
        error = std::string("vulkan: ") + what + " colour " + error;
        return false;
    }
    if (s_attColorBind.imageId != t->color.imageId ||
        s_attColorBind.generation != t->color.generation || !s_attColorBind.img)
    {
        error = std::string("vulkan: ") + what + " colour attachment backend bind missing/stale";
        return false;
    }
    outColor = s_attColorBind.img;
    if (t->compat.hasDepth)
    {
        if (!t->depth.used || !t->depth.acquired)
        {
            error = std::string("vulkan: ") + what + " depth attachment not retained";
            return false;
        }
        if (!NativeRenderTarget::LookupAttachment(t->depth, &live, &error))
        {
            error = std::string("vulkan: ") + what + " depth " + error;
            return false;
        }
        if (s_attDepthBind.imageId != t->depth.imageId ||
            s_attDepthBind.generation != t->depth.generation || !s_attDepthBind.img)
        {
            error = std::string("vulkan: ") + what + " depth attachment backend bind missing/stale";
            return false;
        }
        outDepth = s_attDepthBind.img;
    }
    if (t->width != s_attColorBind.w || t->height != s_attColorBind.h)
    {
        error = std::string("vulkan: ") + what + " sealed target size disagrees with attachment";
        return false;
    }
    (void)outDepth;
    return true;
}

static bool DrainFrameSlot(FrameSlot& fr, std::string& error, bool accountEfbCopy = false)
{
    if (!fr.recording) return true;
    EndEfbPass(fr);
    CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
    fr.recording = false;
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fr.cmd;
    const uint64_t t0 = accountEfbCopy ? MonoNs() : 0;
    Vk_NoteSubmit("drain", s_frameIdx, s_drawsInCb);
    VkResult sr = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
    const uint64_t t1 = accountEfbCopy ? MonoNs() : 0;
    if (sr != VK_SUCCESS)
    {
        if (sr == VK_ERROR_DEVICE_LOST)
        {
            s_deviceLost = true;
            Vk_NoteDeviceLost(sr, "vkQueueSubmit drain");
        }
        error = "vkQueueSubmit (drain) failed";
        return false;
    }
    MarkFrameSubmitted(fr);
    const uint64_t tw0 = accountEfbCopy ? MonoNs() : 0;
    pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
    ResolveGpuTimestamps();
    if (accountEfbCopy)
    {
        s_stats.efbCopySubmitNs += (t1 - t0);
        s_stats.efbCopyFenceWaits++;
        s_stats.efbCopyFenceWaitNs += MonoNs() - tw0;
    }
    // A5q: other slots may still sample images queued in s_texRetire / s_efbCopyRetire.
    if (!s_texRetire.empty() || !s_efbCopyRetire.empty())
        WaitAllFrameFences();
    RetireEfbCopyEntries();
    // GPU idle for this slot — recycle host-visible arenas (do not wrap into live ranges).
    ResetFrameDescriptors();
    s_dynUboPos = 0;
    s_xfRingPos = 0;
    s_xfUploaded = false;
    s_xfLastHash = 0;
    s_xfLastOff = 0;
    s_xfLastBytes = 0;
    s_xfLastGen = 0;
    s_xfPrevBindOff = ~0ull;
    s_stats.xfRingWraps++;
    fr.vbPos = 0;
    fr.ibPos = 0;
    ResetInlineCopyBudget();
    return true;
}

// A4l: bound CB size without discarding XF/descriptor/VB arenas (unlike DrainFrameSlot).
// Used when the inline EFB-copy budget trips mid-frame — avoids A4g-class XF disruption.
static bool SoftSubmitContinue(FrameSlot& fr, std::string& error, bool accountEfbCopy)
{
    if (!fr.recording) return true;
    EndEfbPass(fr);
    CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
    fr.recording = false;
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fr.cmd;
    const uint64_t t0 = accountEfbCopy ? MonoNs() : 0;
    Vk_NoteSubmit("soft", s_frameIdx, s_drawsInCb);
    VkResult sr = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
    const uint64_t t1 = accountEfbCopy ? MonoNs() : 0;
    if (sr != VK_SUCCESS)
    {
        if (sr == VK_ERROR_DEVICE_LOST)
        {
            s_deviceLost = true;
            Vk_NoteDeviceLost(sr, "vkQueueSubmit soft");
        }
        error = "vkQueueSubmit (soft) failed";
        return false;
    }
    MarkFrameSubmitted(fr);
    const uint64_t tw0 = accountEfbCopy ? MonoNs() : 0;
    pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
    ResolveGpuTimestamps();
    if (accountEfbCopy)
    {
        s_stats.efbCopySubmitNs += (t1 - t0);
        s_stats.efbCopyFenceWaits++;
        s_stats.efbCopyFenceWaitNs += MonoNs() - tw0;
        s_stats.efbCopySoftFlushes++;
    }
    if (!s_texRetire.empty() || !s_efbCopyRetire.empty())
        WaitAllFrameFences();
    RetireEfbCopyEntries(); // also clears s_descCache
    ResetInlineCopyBudget();
    // Re-open the same slot; keep vb/ib/xf/dynUbo positions (GPU retired prior ranges).
    pfn_vkResetCommandBuffer(fr.cmd, 0);
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (pfn_vkBeginCommandBuffer(fr.cmd, &bi) != VK_SUCCESS)
    {
        error = "soft BeginCommandBuffer failed";
        return false;
    }
    // Reset after Begin succeeded so a failure leaves the fence signaled, not unsubmitted.
    pfn_vkResetFences(Vk_GetDevice(), 1, &fr.fence);
    s_frameFenceSubmitted[s_frameIdx] = false;
    fr.recording = true;
    OpenCbTimestamp(fr.cmd);
    fr.inEfbPass = false;
    // A81: RetireEfbCopyEntries already cleared sticky; re-assert after the new CB begin
    // so SoftSubmitContinue never reuses prior-CB bind skip state.
    InvalidateStickyDesc();
    return true;
}

static bool LookupEfbCopyLocked(const NativeEfbCopyLookup& look, VkImageView& outView, uint32_t& outW,
                                uint32_t& outH)
{
    s_stats.efbLookupAttempts++;
    const uint32_t key = EfbCopyKey(look.destKey);
    if (!key)
    {
        s_stats.efbLookupMisses++;
        return false;
    }
    auto it = s_efbCopyCache.find(key);
    if (it == s_efbCopyCache.end() || !it->second.img.view)
    {
        s_stats.efbLookupMisses++;
        return false;
    }
    EfbCopyCacheEntry& e = it->second;
    // A7m: freshness from sealed NativeEfbCopyLookup — never hash guest RAM here.
    // Same-frame (look.gxFrame == entry.hashedFrame) or gxFrame==~0u (bind skip) hits.
    // Cross-frame requires matching boundary-captured fingerprint.
    if (!NativeEfb_FreshnessHit(look, e.hashedFrame, e.ramHash, e.ramSize))
    {
        if (look.gxFrame != ~0u && look.gxFrame != e.hashedFrame)
        {
            if (e.ramSize == 0 || !look.hasRamFingerprint) s_stats.efbFreshNoFp++;
            else s_stats.efbFreshFpMismatch++;
        }
        s_stats.efbLookupMisses++;
        return false;
    }
    if (look.gxFrame != ~0u && look.gxFrame == e.hashedFrame) s_stats.efbFreshSameFrame++;
    else if (look.hasRamFingerprint && look.gxFrame != ~0u) s_stats.efbFreshFpMatch++;
    outView = e.img.view;
    outW = e.w;
    outH = e.h;
    s_stats.efbLookupHits++;
    return true;
}

static VkPipeline GetOrCreatePipe(const PipeKey& key, std::string& error)
{
    const uint64_t tL0 = MonoNs();
    auto it = s_pipes.find(key);
    s_stats.pipeLookupNs += MonoNs() - tL0;
    if (it != s_pipes.end())
    {
        s_stats.pipelineHits++;
        return it->second;
    }
    s_stats.pipelineMisses++;

    // A7k: vertex input + fixed state from sealed NativePipeline (not GX BP / VCD).
    const NativeVertex::Layout* layout = key.layout;
    NativeVertex::Layout fallback{};
    if (!layout)
    {
        if (!NativeVertex::FromHostComponents(0, fallback))
        {
            error = "native vertex layout missing";
            return VK_NULL_HANDLE;
        }
        layout = &fallback;
    }
    if (layout->stride == 0 || layout->attrCount == 0 || layout->attrCount > 16)
    {
        error = "invalid native vertex layout";
        return VK_NULL_HANDLE;
    }

    VkVertexInputBindingDescription bind{};
    bind.binding = layout->binding;
    bind.stride = layout->stride;
    bind.inputRate = layout->rate == NativeVertex::InputRate::PerVertex ? VK_VERTEX_INPUT_RATE_VERTEX
                                                                         : VK_VERTEX_INPUT_RATE_INSTANCE;

    VkVertexInputAttributeDescription attrs[16]{};
    uint32_t nAttr = 0;
    for (uint32_t i = 0; i < layout->attrCount && i < 16; i++)
    {
        const NativeVertex::Attribute& a = layout->attrs[i];
        const VkFormat fmt = HostFormatToVk(a.format);
        if (fmt == VK_FORMAT_UNDEFINED)
        {
            error = "unsupported host vertex format";
            return VK_NULL_HANDLE;
        }
        attrs[nAttr].location = a.location;
        attrs[nAttr].binding = layout->binding;
        attrs[nAttr].format = fmt;
        attrs[nAttr].offset = a.offset;
        nAttr++;
    }

    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = 1;
    vi.pVertexBindingDescriptions = &bind;
    vi.vertexAttributeDescriptionCount = nAttr;
    vi.pVertexAttributeDescriptions = attrs;

    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = key.topology == NativeDraw::Topology::LineList    ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                  : key.topology == NativeDraw::Topology::PointList ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                                                                    : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    // A89: sealed host CullMode + CW fronts (Colors). No GfxCullHwMode / GfxCull.
    rs.cullMode = NativeCullModeToVk(key.cull);
    rs.frontFace = key.frontFaceClockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = key.depthTest ? VK_TRUE : VK_FALSE;
    ds.depthWriteEnable = key.depthWrite ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = NativeCompareOpToVk(key.depthCompare);

    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = key.colorWriteMask & 0xF;
    // A88: sealed host factors. Preserve pre-A88 behaviour: logic-op mode does not
    // enable Vk logic ops (blendEnable clear → no blend); subtract uses ONE/ONE.
    if (key.blendEnable)
    {
        ba.blendEnable = VK_TRUE;
        if (key.blendSubtract || key.colorBlendOp == NativePipeline::BlendOp::ReverseSubtract)
        {
            ba.srcColorBlendFactor = ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
            ba.colorBlendOp = VK_BLEND_OP_REVERSE_SUBTRACT;
            ba.srcAlphaBlendFactor = ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            ba.alphaBlendOp = VK_BLEND_OP_REVERSE_SUBTRACT;
        }
        else
        {
            ba.srcColorBlendFactor = NativeBlendFactorToVk(key.srcColorFactor);
            ba.dstColorBlendFactor = NativeBlendFactorToVk(key.dstColorFactor);
            ba.colorBlendOp = VK_BLEND_OP_ADD;
            ba.srcAlphaBlendFactor = NativeBlendFactorToVk(key.srcAlphaFactor);
            ba.dstAlphaBlendFactor = NativeBlendFactorToVk(key.dstAlphaFactor);
            ba.alphaBlendOp = VK_BLEND_OP_ADD;
        }
    }
    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    // logicOpEnable/logicOp are sealed for fingerprint identity; Vulkan leaves logic
    // ops disabled to preserve pre-A88 guest-visible behaviour (blend path only).
    (void)key.logicOpEnable;
    (void)key.logicOp;

    VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;

    auto vit = s_vsModuleCache.find(key.vsKeyHash);
    auto fit = s_fsModuleCache.find(key.psKeyHash);
    if (vit == s_vsModuleCache.end() || fit == s_fsModuleCache.end())
    {
        error = "shader modules missing for pipeline";
        return VK_NULL_HANDLE;
    }
    const uint64_t tC0 = MonoNs();

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vit->second;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fit->second;
    stages[1].pName = "main";

    VkGraphicsPipelineCreateInfo pci{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dy;
    pci.layout = s_pipeLayout;
    pci.renderPass = s_efbPass;

    VkPipeline pipe = VK_NULL_HANDLE;
    const VkPipelineCache cache = s_pipelineCache;
    if (cache) s_stats.pipeCacheCreateUses++;
    if (pfn_vkCreateGraphicsPipelines(Vk_GetDevice(), cache, 1, &pci, nullptr, &pipe) != VK_SUCCESS)
    {
        s_stats.pipeCreateNs += MonoNs() - tC0;
        error = "pfn_vkCreateGraphicsPipelines (GX) failed";
        return VK_NULL_HANDLE;
    }
    if (cache) s_pipelineCacheDirty = true;
    s_pipes[key] = pipe;
    s_stats.pipeCreateNs += MonoNs() - tC0;
    LOG_INFO("vulkan gx: created pipeline topo={} cull={} blendEn={} cwm={:x} depth={}/{}",
             (int)key.topology, (int)key.cull, (int)key.blendEnable, (unsigned)key.colorWriteMask,
             (int)key.depthTest, (int)key.depthWrite);
    return pipe;
}

static bool UploadTex(const GfxTexBind& t, VkImageView& outView, std::string& error)
{
    if (!t.use)
    {
        outView = s_whiteTex.view;
        return true;
    }
    if (t.efbCopyAddr)
    {
        const uint64_t tE0 = MonoNs();
        uint32_t ew = 0, eh = 0;
        // Frame already validated in renderer Flush; ~0u skips re-hash under draw lock.
        {
            NativeEfbCopyLookup look{};
            look.destKey = t.efbCopyAddr;
            look.gxFrame = ~0u; // Flush already validated freshness
            if (LookupEfbCopyLocked(look, outView, ew, eh))
            {
                s_stats.texEfbNs += MonoNs() - tE0;
                s_stats.texEfbLookups++;
                return true;
            }
        }
        outView = s_whiteTex.view;
        s_stats.texEfbNs += MonoNs() - tE0;
        s_stats.texEfbLookups++;
        return true;
    }
    // A5q: content-hash validated cache (D3D GetTexture parity). Key alone is insufficient —
    // guest RAM at the same EA/fmt/size is routinely overwritten (texture flicker).
    {
        const uint64_t tL0 = MonoNs();
        auto it = s_texCache.find(t.key);
        if (it != s_texCache.end() && it->second.img.view && t.contentHash != 0 &&
            it->second.hash == t.contentHash)
        {
            outView = it->second.img.view;
            s_stats.texCacheHits++;
            s_stats.texLookupNs += MonoNs() - tL0;
            return true;
        }
        if (it != s_texCache.end() && it->second.img.view && t.contentHash != 0 &&
            it->second.hash != t.contentHash)
            s_stats.texCacheHashMiss++;
        s_stats.texLookupNs += MonoNs() - tL0;
    }
    const uint64_t tU0 = MonoNs();
    // A7n: prefer sealed NativeTexture::Upload (host RGBA8). Fall back to sealed rgba
    // pointers for older test paths. Never decode GX formats or touch guest RAM here.
    const NativeTexture::Upload* up = t.nativeUpload;
    if (up && !NativeTexture::Validate(*up))
    {
        error = "native texture upload invalid";
        return false;
    }
    if ((!up || up->levels == 0) && (!t.rgba || t.w == 0 || t.h == 0))
    {
        outView = s_whiteTex.view;
        return true;
    }
    const uint32_t levels = up ? std::max(1u, std::min(up->levels, 16u))
                               : std::max(1u, std::min(t.levels, 16u));
    const uint32_t baseW = up ? up->id.width : t.w;
    const uint32_t baseH = up ? up->id.height : t.h;
    if (!baseW || !baseH)
    {
        outView = s_whiteTex.view;
        return true;
    }
    FrameSlot& fr = s_frames[s_frameIdx];
    if (!EnsureFrameRecording(fr, error)) return false;
    EndEfbPass(fr);

    auto align4 = [](VkDeviceSize v) { return (v + 3) & ~VkDeviceSize(3); };
    VkDeviceSize stagingOff = align4(s_stagingPos);
    std::vector<VkBufferImageCopy> copies;
    copies.reserve(levels);
    uint32_t lw = baseW, lh = baseH;
    VkDeviceSize uploaded = 0;
    for (uint32_t lv = 0; lv < levels; lv++)
    {
        const uint32_t* px = nullptr;
        uint32_t mw = 0, mh = 0;
        if (up)
        {
            px = up->level[lv].pixels;
            mw = up->level[lv].width;
            mh = up->level[lv].height;
        }
        else
        {
            px = lv == 0 ? t.rgba : (t.mipRgba[lv] ? t.mipRgba[lv] : nullptr);
            mw = lv == 0 ? t.w : (t.mipW[lv] ? t.mipW[lv] : std::max(1u, lw / 2));
            mh = lv == 0 ? t.h : (t.mipH[lv] ? t.mipH[lv] : std::max(1u, lh / 2));
        }
        if (!px)
        {
            error = "mip level missing rgba";
            return false;
        }
        const VkDeviceSize bytes = (VkDeviceSize)mw * mh * 4;
        if (bytes > s_staging.size)
        {
            error = "texture larger than staging buffer";
            return false;
        }
        if (stagingOff + bytes > s_staging.size)
        {
            if (!DrainFrameSlot(fr, error)) return false;
            s_stagingPos = 0;
            stagingOff = 0;
            if (!EnsureFrameRecording(fr, error)) return false;
        }
        memcpy((uint8_t*)s_staging.mapped + stagingOff, px, (size_t)bytes);
        VkBufferImageCopy region{};
        region.bufferOffset = stagingOff;
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.mipLevel = lv;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = { mw, mh, 1 };
        copies.push_back(region);
        uploaded += bytes;
        stagingOff += bytes;
        stagingOff = align4(stagingOff);
        lw = mw;
        lh = mh;
    }
    s_stagingPos = stagingOff;

    TexCacheEntry e{};
    e.key = t.key;
    e.hash = t.contentHash;
    e.w = baseW;
    e.h = baseH;
    if (!CreateImg2D(e.img, baseW, baseH, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, levels))
    {
        error = "CreateImg2D tex failed";
        return false;
    }
    Barrier(fr.cmd, e.img.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT, levels);
    pfn_vkCmdCopyBufferToImage(fr.cmd, s_staging.buf, e.img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               (uint32_t)copies.size(), copies.data());
    Barrier(fr.cmd, e.img.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, levels);

    // Retire previous image for this key (in-flight descriptors may still reference it).
    // Cache lookup removal ≠ destroy — image stays alive until WaitAllFrameFences.
    {
        auto it = s_texCache.find(t.key);
        if (it != s_texCache.end() && it->second.img.img)
        {
            s_texRetire.push_back(it->second.img);
            s_stats.texRetireQueued++;
            it->second.img = {};
            InvalidateStickyDesc();
            s_descCache.clear();
        }
    }
    e.generation = ++s_texImageGeneration;
    s_stats.texGenerations = s_texImageGeneration;
    s_texCache[t.key] = std::move(e);
    outView = s_texCache[t.key].img.view;
    s_stats.texUploads++;
    if (levels > 1) s_stats.texMipUploads++;
    s_stats.uploadBytes += uploaded;
    s_stats.texUploadNs += MonoNs() - tU0;
    return true;
}

// A4d: never update a descriptor set after it has been bound in the current CB
// (Vulkan forbids that without UPDATE_AFTER_BIND). Allocate a fresh set per draw.
static bool s_allocNeedFlush = false;

// Out-params for BindDescriptorSets dynamic offsets (VS then PS).
static uint32_t s_lastDynOffs[3]{}; // A125: [xf,vs,ps] when dyn XF; else [vs,ps]

static bool AllocDrawDescriptors(const NativeDrawPacket& batch, VkImageView views[8], VkSampler samps[8],
                                 VkDescriptorSet& outSet, std::string& error)
{
    // Never reset the pool while the current CB still references allocated sets.
    // Exhaustion → signal caller to flushFrame (submit + wait + reset), then retry.
    s_allocNeedFlush = false;
    static int s_descCacheEnv = -1;
    if (s_descCacheEnv < 0)
    {
        // Default OFF: TR1 load/outdoor hangs reproduced with cache on (watchdog, no
        // Validation Error) even after clearing on EFB retire. Dynamic UBO remains on
        // so SCR_A4N_DESC_CACHE=1 can be re-tested without a layout change.
        // A5l sticky reuse is independent (last-draw only; not this map).
        const char* e = std::getenv("SCR_A4N_DESC_CACHE");
        s_descCacheEnv = (e && e[0] == '1') ? 1 : 0;
        s_useDynUbo = true;
    }
    constexpr VkDeviceSize kUboAlign = 256;
    auto alignUbo = [](VkDeviceSize v) { return (v + kUboAlign - 1) / kUboAlign * kUboAlign; };

    const bool xfDyn = XfDynamicSsboEnabled();
    DescCacheKey key{};
    // A125: XF offset is bind-time dynamic — omit from set identity.
    key.xfOff = xfDyn ? 0 : s_xfBindOffset;
    for (int i = 0; i < 8; i++)
    {
        key.views[i] = views[i];
        key.samps[i] = samps[i];
    }

    const bool a5lSticky = A5lStickyDescEnabled();
    const bool descOpt = VkDescriptorOptEnabled();
    const bool a128 = DescParamGenStickyEnabled();
    // A5l full sticky: views/samps + params → reuse set and vs/ps dynOffs (skip UBO write).
    // A120 disabled equality full sticky. A128 restores it via sealed paramGeneration.
    auto applyFullSticky = [&]() {
        outSet = s_stickyDesc.set;
        if (xfDyn)
        {
            s_lastDynOffs[0] = (uint32_t)s_xfBindOffset;
            s_lastDynOffs[1] = s_stickyDesc.dynOffs[1];
            s_lastDynOffs[2] = s_stickyDesc.dynOffs[2];
        }
        else
        {
            s_lastDynOffs[0] = s_stickyDesc.dynOffs[0];
            s_lastDynOffs[1] = s_stickyDesc.dynOffs[1];
        }
        s_stats.descStickyFull++;
    };
    if (a5lSticky && s_stickyDesc.valid && s_stickyDesc.key == key && batch.hasShaderParams)
    {
        if (a128 && batch.paramGeneration != 0 &&
            batch.paramGeneration == s_stickyDesc.paramGeneration)
        {
            applyFullSticky();
            return true;
        }
        if (!descOpt && s_stickyDesc.params == batch.shaderParams &&
            (!batch.resourceBindings.sealed || s_stickyDesc.bindings == batch.resourceBindings))
        {
            applyFullSticky();
            return true;
        }
    }

    if (!batch.hasShaderParams)
    {
        error = "native shader parameters missing";
        return false;
    }

    const uint64_t tAlloc0 = MonoNs();
    const VkDeviceSize vsOff = alignUbo(s_dynUboPos);
    const VkDeviceSize psOff = alignUbo(vsOff + sizeof(NativeShader::GpuVertexUbo));
    const VkDeviceSize slotEnd = alignUbo(psOff + sizeof(NativeShader::GpuFragmentUbo));
    if (slotEnd > s_dynUbo.size)
    {
        s_allocNeedFlush = true;
        error = "per-frame dynUbo exhausted (flush required)";
        return false;
    }
    // A7o: serialize native parameters into explicit GPU UBO layouts (no VSConstants memcpy).
    // A120: VertexParams/FragmentParams are layout-identical to Gpu*Ubo — bulk memcpy into
    // the mapped dynUbo slot (skips stack temps + field-wise Serialize + second copy).
    const uint64_t tSer0 = MonoNs();
    uint8_t* dynBase = (uint8_t*)s_dynUbo.mapped;
    if (descOpt)
    {
        static_assert(sizeof(NativeShader::GpuVertexUbo) == sizeof(NativeShader::VertexParams),
                      "GpuVertexUbo↔VertexParams");
        static_assert(sizeof(NativeShader::GpuFragmentUbo) == sizeof(NativeShader::FragmentParams),
                      "GpuFragmentUbo↔FragmentParams");
        std::memcpy(dynBase + vsOff, &batch.shaderParams.vertex, sizeof(NativeShader::GpuVertexUbo));
        std::memcpy(dynBase + psOff, &batch.shaderParams.fragment, sizeof(NativeShader::GpuFragmentUbo));
        s_stats.descUboBulkCopy++;
    }
    else
    {
        NativeShader::GpuVertexUbo vsGpu{};
        NativeShader::GpuFragmentUbo psGpu{};
        NativeShader::SerializeVertex(batch.shaderParams.vertex, vsGpu);
        NativeShader::SerializeFragment(batch.shaderParams.fragment, psGpu);
        std::memcpy(dynBase + vsOff, &vsGpu, sizeof(vsGpu));
        std::memcpy(dynBase + psOff, &psGpu, sizeof(psGpu));
    }
    s_stats.descSerializeNs += MonoNs() - tSer0;
    s_dynUboPos = slotEnd;
    if (xfDyn)
    {
        s_lastDynOffs[0] = (uint32_t)s_xfBindOffset;
        s_lastDynOffs[1] = (uint32_t)vsOff;
        s_lastDynOffs[2] = (uint32_t)psOff;
    }
    else
    {
        s_lastDynOffs[0] = (uint32_t)vsOff;
        s_lastDynOffs[1] = (uint32_t)psOff;
    }
    s_stats.descAllocNs += MonoNs() - tAlloc0;

    // A5l partial sticky: same XF+textures → reuse set; new dynamic UBO offsets only.
    // A125: key ignores xfOff, so this hits across XF slot uploads when views/samps match.
    if (a5lSticky && s_stickyDesc.valid && s_stickyDesc.key == key)
    {
        outSet = s_stickyDesc.set;
        s_stickyDesc.dynOffs[0] = s_lastDynOffs[0];
        s_stickyDesc.dynOffs[1] = s_lastDynOffs[1];
        s_stickyDesc.dynOffs[2] = s_lastDynOffs[2];
        // A120: skip ~1 KiB params/bindings sticky refresh (only needed for equality full sticky).
        if (!descOpt)
        {
            s_stickyDesc.params = batch.shaderParams;
            if (batch.resourceBindings.sealed) s_stickyDesc.bindings = batch.resourceBindings;
        }
        if (a128) s_stickyDesc.paramGeneration = batch.paramGeneration;
        s_stats.descStickyPartial++;
        return true;
    }

    if (s_descCacheEnv)
    {
        auto it = s_descCache.find(key);
        if (it != s_descCache.end())
        {
            s_stats.descCacheHits++;
            outSet = it->second;
            if (a5lSticky)
            {
                s_stickyDesc.valid = true;
                s_stickyDesc.key = key;
                s_stickyDesc.set = it->second;
                s_stickyDesc.dynOffs[0] = s_lastDynOffs[0];
                s_stickyDesc.dynOffs[1] = s_lastDynOffs[1];
                s_stickyDesc.dynOffs[2] = s_lastDynOffs[2];
                if (!descOpt)
                {
                    s_stickyDesc.params = batch.shaderParams;
                    if (batch.resourceBindings.sealed) s_stickyDesc.bindings = batch.resourceBindings;
                }
                if (a128) s_stickyDesc.paramGeneration = batch.paramGeneration;
            }
            return true;
        }
    }

    if (s_descCursor >= s_frameDescSets.size())
    {
        s_allocNeedFlush = true;
        error = "per-frame descriptor exhausted (flush required)";
        return false;
    }
    VkDescriptorSet set = s_frameDescSets[s_descCursor++];
    const uint64_t tUp0 = MonoNs();

    VkDescriptorBufferInfo xf{};
    xf.buffer = s_xfBuf.buf;
    // A125: offset=0 + dynamic bind; legacy: bake s_xfBindOffset into the set.
    xf.offset = xfDyn ? 0 : s_xfBindOffset;
    // Bind the full 16 KiB slot. A4n may only memcpy 0x680 floats into the slot, but
    // unsized SSBO reads past that must stay in-range — a tight 0x680 descriptor hung
    // the GPU during TR1 load (watchdog, no Validation Error).
    xf.range = kXfSlotBytes;
    // Dynamic UBO: descriptor stores buffer+range; bind-time offset selects the slot.
    VkDescriptorBufferInfo vs{};
    vs.buffer = s_dynUbo.buf;
    vs.offset = 0;
    vs.range = sizeof(NativeShader::GpuVertexUbo);
    VkDescriptorBufferInfo ps{};
    ps.buffer = s_dynUbo.buf;
    ps.offset = 0;
    ps.range = sizeof(NativeShader::GpuFragmentUbo);
    VkDescriptorImageInfo imgs[8]{};
    for (int i = 0; i < 8; i++)
    {
        imgs[i].sampler = samps[i];
        imgs[i].imageView = views[i];
        imgs[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }

    VkWriteDescriptorSet writes[4]{};
    for (int i = 0; i < 4; i++)
    {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = set;
        writes[i].dstBinding = (uint32_t)i;
    }
    writes[0].descriptorType =
        xfDyn ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].descriptorCount = 1;
    writes[0].pBufferInfo = &xf;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &vs;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    writes[2].descriptorCount = 1;
    writes[2].pBufferInfo = &ps;
    writes[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[3].descriptorCount = 8;
    writes[3].pImageInfo = imgs;
    pfn_vkUpdateDescriptorSets(Vk_GetDevice(), 4, writes, 0, nullptr);
    s_stats.descUpdateNs += MonoNs() - tUp0;
    s_stats.descUpdates++;
    s_stats.descCacheMisses++;
    s_stats.descStickyMiss++;
    if (s_descCacheEnv) s_descCache.emplace(key, set);
    if (a5lSticky)
    {
        s_stickyDesc.valid = true;
        s_stickyDesc.key = key;
        s_stickyDesc.set = set;
        s_stickyDesc.dynOffs[0] = s_lastDynOffs[0];
        s_stickyDesc.dynOffs[1] = s_lastDynOffs[1];
        s_stickyDesc.dynOffs[2] = s_lastDynOffs[2];
        if (!descOpt)
        {
            s_stickyDesc.params = batch.shaderParams;
            if (batch.resourceBindings.sealed) s_stickyDesc.bindings = batch.resourceBindings;
        }
        if (a128) s_stickyDesc.paramGeneration = batch.paramGeneration;
    }
    outSet = set;
    return true;
}

static void ResetFrameDescriptors()
{
    // Only safe when no CB referencing these sets is in flight (caller waited).
    s_descCache.clear();
    InvalidateStickyDesc();
    pfn_vkResetDescriptorPool(Vk_GetDevice(), s_descPool, 0);
    std::vector<VkDescriptorSetLayout> layouts(s_frameDescSets.size(), s_dsl);
    VkDescriptorSetAllocateInfo dai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dai.descriptorPool = s_descPool;
    dai.descriptorSetCount = (uint32_t)layouts.size();
    dai.pSetLayouts = layouts.data();
    pfn_vkAllocateDescriptorSets(Vk_GetDevice(), &dai, s_frameDescSets.data());
    s_descCursor = 0;
}

static void DestroyCopyUtil()
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return;
    for (auto& kv : s_efbCopyCache)
        DestroyEfbCopyEntry(kv.second);
    s_efbCopyCache.clear();
    RetireEfbCopyEntries();
    DestroyImg(s_efbColorSnap);
    DestroyImg(s_efbDepthSnap);
    if (s_copyPipe) pfn_vkDestroyPipeline(dev, s_copyPipe, nullptr);
    if (s_copyPass) pfn_vkDestroyRenderPass(dev, s_copyPass, nullptr);
    if (s_copyLayout) pfn_vkDestroyPipelineLayout(dev, s_copyLayout, nullptr);
    if (s_copyPool) pfn_vkDestroyDescriptorPool(dev, s_copyPool, nullptr);
    if (s_copyDsl) pfn_vkDestroyDescriptorSetLayout(dev, s_copyDsl, nullptr);
    if (s_copyVs) pfn_vkDestroyShaderModule(dev, s_copyVs, nullptr);
    if (s_copyFs) pfn_vkDestroyShaderModule(dev, s_copyFs, nullptr);
    s_copyPipe = VK_NULL_HANDLE;
    s_copyPass = VK_NULL_HANDLE;
    s_copyLayout = VK_NULL_HANDLE;
    s_copyPool = VK_NULL_HANDLE;
    s_copyDsl = VK_NULL_HANDLE;
    s_copySet = VK_NULL_HANDLE;
    s_copyVs = s_copyFs = VK_NULL_HANDLE;
}

static bool InitCopyUtil(std::string& error)
{
    VkDevice dev = Vk_GetDevice();
    if (!CreateImg2D(s_efbColorSnap, s_efbW, s_efbH, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT))
    {
        error = "efb color snap failed";
        return false;
    }
    if (!CreateImg2D(s_efbDepthSnap, s_efbW, s_efbH, VK_FORMAT_D32_SFLOAT,
                     VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT))
    {
        error = "efb depth snap failed";
        return false;
    }

    std::vector<uint32_t> vspv, fspv;
    if (!VkSpv_CompileGlsl(kCopyVertGlsl, "vert", vspv, error) ||
        !VkSpv_CompileGlsl(kCopyFragGlsl, "frag", fspv, error))
    {
        error = "efb-copy SPIR-V compile failed: " + error;
        return false;
    }
    s_copyVs = MakeModule(vspv.data(), (uint32_t)vspv.size());
    s_copyFs = MakeModule(fspv.data(), (uint32_t)fspv.size());
    if (!s_copyVs || !s_copyFs)
    {
        error = "efb-copy shader modules failed";
        return false;
    }

    {
        VkAttachmentDescription att{};
        att.format = VK_FORMAT_R8G8B8A8_UNORM;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference cref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &cref;
        VkRenderPassCreateInfo rpci{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        if (pfn_vkCreateRenderPass(dev, &rpci, nullptr, &s_copyPass) != VK_SUCCESS)
        {
            error = "efb-copy render pass failed";
            return false;
        }
    }

    {
        VkDescriptorSetLayoutBinding binds[2]{};
        binds[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        binds[1] = { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
        VkDescriptorSetLayoutCreateInfo lci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        lci.bindingCount = 2;
        lci.pBindings = binds;
        if (pfn_vkCreateDescriptorSetLayout(dev, &lci, nullptr, &s_copyDsl) != VK_SUCCESS)
        {
            error = "efb-copy dsl failed";
            return false;
        }
        VkPushConstantRange pcr{};
        pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pcr.offset = 0;
        pcr.size = sizeof(CopyUtilUbo);
        VkPipelineLayoutCreateInfo plci{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &s_copyDsl;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &pcr;
        if (pfn_vkCreatePipelineLayout(dev, &plci, nullptr, &s_copyLayout) != VK_SUCCESS)
        {
            error = "efb-copy pipeline layout failed";
            return false;
        }
        VkDescriptorPoolSize ps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpi.maxSets = 1;
        dpi.poolSizeCount = 1;
        dpi.pPoolSizes = &ps;
        if (pfn_vkCreateDescriptorPool(dev, &dpi, nullptr, &s_copyPool) != VK_SUCCESS)
        {
            error = "efb-copy descriptor pool failed";
            return false;
        }
        VkDescriptorSetAllocateInfo dai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        dai.descriptorPool = s_copyPool;
        dai.descriptorSetCount = 1;
        dai.pSetLayouts = &s_copyDsl;
        if (pfn_vkAllocateDescriptorSets(dev, &dai, &s_copySet) != VK_SUCCESS)
        {
            error = "efb-copy descriptor set failed";
            return false;
        }
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = s_copyVs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = s_copyFs;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;
    VkPipelineColorBlendAttachmentState ba{};
    ba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo pci{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    pci.stageCount = 2;
    pci.pStages = stages;
    pci.pVertexInputState = &vi;
    pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp;
    pci.pRasterizationState = &rs;
    pci.pMultisampleState = &ms;
    pci.pDepthStencilState = &ds;
    pci.pColorBlendState = &cb;
    pci.pDynamicState = &dy;
    pci.layout = s_copyLayout;
    pci.renderPass = s_copyPass;
    if (pfn_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pci, nullptr, &s_copyPipe) != VK_SUCCESS)
    {
        error = "efb-copy pipeline failed";
        return false;
    }

    VkDescriptorImageInfo snapColor{};
    snapColor.sampler = s_sampLinear;
    snapColor.imageView = s_efbColorSnap.view;
    snapColor.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkDescriptorImageInfo snapDepth{};
    snapDepth.sampler = s_sampLinear;
    snapDepth.imageView = s_efbDepthSnap.view;
    snapDepth.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkWriteDescriptorSet writes[2]{};
    for (int i = 0; i < 2; i++)
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = s_copySet;
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].descriptorCount = 1;
    writes[0].pImageInfo = &snapColor;
    writes[1].dstSet = s_copySet;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].descriptorCount = 1;
    writes[1].pImageInfo = &snapDepth;
    pfn_vkUpdateDescriptorSets(dev, 2, writes, 0, nullptr);
    return true;
}

static bool EnsureEfbCopyDest(EfbCopyCacheEntry& e, uint32_t rw, uint32_t rh, uint32_t tw, uint32_t th)
{
    VkDevice dev = Vk_GetDevice();
    if (e.img.view && e.w == rw && e.h == rh) return true;
    // A4l: defer destroy until after a GPU wait — size churn must not force a mid-CB sync.
    if (e.img.view || e.fb)
    {
        s_efbCopyRetire.push_back(std::move(e));
        s_stats.efbRetireQueued++;
        e = {};
    }
    if (!CreateImg2D(e.img, rw, rh, VK_FORMAT_R8G8B8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT))
        return false;
    e.w = rw;
    e.h = rh;
    e.tw = tw;
    e.th = th;
    e.genId = 0; // new image → UNDEFINED layout path in RecordEfbCopyCommands
    VkFramebufferCreateInfo fi{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
    fi.renderPass = s_copyPass;
    fi.attachmentCount = 1;
    fi.pAttachments = &e.img.view;
    fi.width = rw;
    fi.height = rh;
    fi.layers = 1;
    if (pfn_vkCreateFramebuffer(dev, &fi, nullptr, &e.fb) != VK_SUCCESS)
        return false;
    return true;
}

} // namespace

void VkGx_ResetSamplers()
{
    // Only flag it. The settings UI calls this from inside VkGx_PresentXfb, which already
    // holds s_mu (locking again deadlocked), and in-flight or recording CBs may still use
    // the cached samplers. PresentXfb destroys them after its fence waits.
    s_samplerResetPending.store(true);
}

bool VkGx_Init(const VkGxInitOptions& opt, std::string& error)
{
    std::lock_guard lk(s_mu);
    if (s_active)
    {
        error = "VkGx already initialised";
        return false;
    }
    // Arena size is fixed at init (host-visible VB/IB). Read A5m before CreateBuf.
    s_arenaBytes = GeomStreamOptEnabled() ? kArenaBytesA5m : kArenaBytesDefault;
    s_stats.geomArenaBytes = s_arenaBytes;
    if (!Vk_IsReady())
    {
        error = "Vk_Init must succeed before VkGx_Init";
        s_stats.backendInitFails++;
        return false;
    }
    if (!LoadFns())
    {
        error = "failed to load Vulkan device functions for GX";
        s_stats.backendInitFails++;
        return false;
    }
    s_scale = std::max(1, opt.efbScale);
    s_efbW = (uint32_t)(kEfbW * s_scale);
    s_efbH = (uint32_t)(kEfbH * s_scale);
    s_stats = {};
    s_unsupCounts.clear();

    VkDevice dev = Vk_GetDevice();

    // EFB render pass: color + depth, LOAD/STORE (clears via CmdClearAttachments).
    {
        VkAttachmentDescription atts[2]{};
        // Match common swapchain UNORM (B8G8R8A8) so vkCmdBlitImage is portable (RADV + NVIDIA).
        atts[0].format = VK_FORMAT_B8G8R8A8_UNORM;
        atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        atts[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        atts[1].format = VK_FORMAT_D32_SFLOAT;
        atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        atts[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        atts[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        VkAttachmentReference colorRef{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
        VkAttachmentReference depthRef{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colorRef;
        sub.pDepthStencilAttachment = &depthRef;
        VkRenderPassCreateInfo rp{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
        rp.attachmentCount = 2;
        rp.pAttachments = atts;
        rp.subpassCount = 1;
        rp.pSubpasses = &sub;
        if (pfn_vkCreateRenderPass(dev, &rp, nullptr, &s_efbPass) != VK_SUCCESS)
        {
            error = "efb render pass failed";
            return false;
        }
    }

    if (!CreateImg2D(s_efbColor, s_efbW, s_efbH, VK_FORMAT_B8G8R8A8_UNORM,
                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                     VK_IMAGE_ASPECT_COLOR_BIT))
    {
        error = "efb color create failed";
        return false;
    }
    if (!CreateImg2D(s_efbDepth, s_efbW, s_efbH, VK_FORMAT_D32_SFLOAT,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                     VK_IMAGE_ASPECT_DEPTH_BIT))
    {
        error = "efb depth create failed";
        return false;
    }

    {
        VkImageView views[2] = { s_efbColor.view, s_efbDepth.view };
        VkFramebufferCreateInfo fi{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = s_efbPass;
        fi.attachmentCount = 2;
        fi.pAttachments = views;
        fi.width = s_efbW;
        fi.height = s_efbH;
        fi.layers = 1;
        if (pfn_vkCreateFramebuffer(dev, &fi, nullptr, &s_efbFb) != VK_SUCCESS)
        {
            error = "efb framebuffer failed";
            return false;
        }
    }

    // A7t: publish host attachment resources, then bind exact refs → Img*.
    ++s_efbGeneration;
    NativeRenderTarget::PublishPrimary(s_efbW, s_efbH, s_efbGeneration,
                                       NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm,
                                       NativeRenderTarget::DepthFormat::D32_Sfloat);
    if (const NativeRenderTarget::Target* pub = NativeRenderTarget::CurrentPrimary())
    {
        BindAttachmentBackend(pub->color, &s_efbColor, true);
        BindAttachmentBackend(pub->depth, &s_efbDepth, false);
    }

    // Transition EFB to attachment layouts + clear once.
    {
        VkCommandPoolCreateInfo pci{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pci.queueFamilyIndex = Vk_GetGraphicsQueueFamily();
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        if (pfn_vkCreateCommandPool(dev, &pci, nullptr, &s_pool) != VK_SUCCESS)
        {
            error = "gx command pool failed";
            return false;
        }
        VkCommandBufferAllocateInfo cai{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        cai.commandPool = s_pool;
        cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cai.commandBufferCount = kFrames + 1;
        VkCommandBuffer cmds[kFrames + 1]{};
        if (pfn_vkAllocateCommandBuffers(dev, &cai, cmds) != VK_SUCCESS)
        {
            error = "gx cmd alloc failed";
            return false;
        }
        for (int i = 0; i < kFrames; i++)
        {
            s_frames[i].cmd = cmds[i];
            VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            if (pfn_vkCreateFence(dev, &fi, nullptr, &s_frames[i].fence) != VK_SUCCESS)
            {
                error = "gx fence failed";
                return false;
            }
            if (!CreateBuf(s_frames[i].vb, s_arenaBytes,
                           VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                  VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ||
                !CreateBuf(s_frames[i].ib, s_arenaBytes,
                           VK_BUFFER_USAGE_INDEX_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
            {
                error = "gx ring buffer alloc failed";
                return false;
            }
        }
        // Dedicated present CB — never shared with the GX draw thread's in-flight recording.
        s_presentCmd = cmds[kFrames];

        {
            VkSemaphoreCreateInfo sei{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            if (pfn_vkCreateSemaphore(dev, &sei, nullptr, &s_efbReadySem) != VK_SUCCESS)
            {
                error = "efb-ready semaphore failed";
                return false;
            }
            s_efbReadySemPending = false;
        }

        // Optional GPU timestamps (SCR_A4M_GPU_TS=1). Harmless if disabled — pool still created
        // only when requested so normal path has zero query overhead.
        s_gpuTs = EnvFlag("SCR_A4M_GPU_TS");
        if (s_gpuTs)
        {
            VkPhysicalDeviceProperties props{};
            auto getProps = LoadInst<PFN_vkGetPhysicalDeviceProperties>("vkGetPhysicalDeviceProperties");
            if (getProps) getProps(Vk_GetPhysicalDevice(), &props);
            s_tsPeriodNs = props.limits.timestampPeriod;
            uint32_t qCount = 0;
            auto getQ = LoadInst<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
                "vkGetPhysicalDeviceQueueFamilyProperties");
            s_tsValidMask = ~0ull;
            if (getQ)
            {
                getQ(Vk_GetPhysicalDevice(), &qCount, nullptr);
                std::vector<VkQueueFamilyProperties> qfp(qCount);
                getQ(Vk_GetPhysicalDevice(), &qCount, qfp.data());
                const uint32_t qf = Vk_GetGraphicsQueueFamily();
                if (qf < qCount && qfp[qf].timestampValidBits > 0 && qfp[qf].timestampValidBits < 64)
                    s_tsValidMask = (1ull << qfp[qf].timestampValidBits) - 1ull;
            }
            VkQueryPoolCreateInfo qci{ VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
            qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qci.queryCount = kTsQueries;
            if (pfn_vkCreateQueryPool(dev, &qci, nullptr, &s_tsPool) != VK_SUCCESS)
            {
                LOG_WARN("A4m: timestamp query pool failed — GPU_TS disabled");
                s_gpuTs = 0;
                s_tsPool = VK_NULL_HANDLE;
            }
            else
            {
                LOG_INFO("A4m: GPU timestamps enabled (period={:.3f} ns)", s_tsPeriodNs);
                s_tsCursor = 0;
                s_tsPending = 0;
                s_tsPairCount = 0;
            }
        }

        VkCommandBuffer setup = cmds[0];
        pfn_vkResetFences(dev, 1, &s_frames[0].fence);
        pfn_vkResetCommandBuffer(setup, 0);
        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        pfn_vkBeginCommandBuffer(setup, &bi);
        Barrier(setup, s_efbColor.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                VK_ACCESS_TRANSFER_WRITE_BIT);
        Barrier(setup, s_efbDepth.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                VK_ACCESS_TRANSFER_WRITE_BIT);
        VkClearColorValue cc{};
        VkImageSubresourceRange cr{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        auto pfnClearColor =
            LoadDev<PFN_vkCmdClearColorImage>("vkCmdClearColorImage");
        auto pfnClearDepth =
            LoadDev<PFN_vkCmdClearDepthStencilImage>("vkCmdClearDepthStencilImage");
        if (pfnClearColor) pfnClearColor(setup, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &cr);
        VkClearDepthStencilValue cd{ 1.0f, 0 };
        VkImageSubresourceRange dr{ VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
        if (pfnClearDepth)
            pfnClearDepth(setup, s_efbDepth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cd, 1, &dr);
        Barrier(setup, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        Barrier(setup, s_efbDepth.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        pfn_vkEndCommandBuffer(setup);
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &setup;
        auto qsubmit = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit");
        qsubmit(Vk_GetGraphicsQueue(), 1, &si, s_frames[0].fence);
        pfn_vkWaitForFences(dev, 1, &s_frames[0].fence, VK_TRUE, UINT64_MAX);
    }

    const VkDeviceSize xfRingBytes = XfRingBytes();
    if (!CreateBuf(s_xfBuf, xfRingBytes,
                   VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                                            VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ||
        !CreateBuf(s_vsUbo, sizeof(VSConstants), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ||
        !CreateBuf(s_psUbo, 64, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ||
        !CreateBuf(s_staging, 16u * 1024u * 1024u, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ||
        !CreateBuf(s_dynUbo, 8u * 1024u * 1024u, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
    {
        error = "gx uniform/ssbo alloc failed";
        return false;
    }
    s_dynUboPos = 0;
    s_xfRingPos = 0;
    s_xfBindOffset = 0;
    s_xfUploaded = false;
    s_stats.xfRingBytes = xfRingBytes;

    // White 1x1
    {
        if (!CreateImg2D(s_whiteTex, 1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT))
        {
            error = "white tex failed";
            return false;
        }
        uint32_t white = 0xFFFFFFFFu;
        memcpy(s_staging.mapped, &white, 4);
        VkCommandBuffer cmd = s_frames[0].cmd;
        pfn_vkResetFences(dev, 1, &s_frames[0].fence);
        pfn_vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        pfn_vkBeginCommandBuffer(cmd, &bi);
        Barrier(cmd, s_whiteTex.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
                VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy region{};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent = { 1, 1, 1 };
        pfn_vkCmdCopyBufferToImage(cmd, s_staging.buf, s_whiteTex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        Barrier(cmd, s_whiteTex.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        pfn_vkEndCommandBuffer(cmd);
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, s_frames[0].fence);
        pfn_vkWaitForFences(dev, 1, &s_frames[0].fence, VK_TRUE, UINT64_MAX);
    }

    {
        VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
        si.magFilter = VK_FILTER_NEAREST;
        si.minFilter = VK_FILTER_NEAREST;
        si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        pfn_vkCreateSampler(dev, &si, nullptr, &s_sampNearest);
        si.magFilter = si.minFilter = VK_FILTER_LINEAR;
        pfn_vkCreateSampler(dev, &si, nullptr, &s_sampLinear);
    }

    if (!InitCopyUtil(error))
    {
        DestroyCopyUtil();
        return false;
    }

    s_blitVs = MakeModule(k_blit_vert_spv, k_blit_vert_spv_words);
    s_blitFs = MakeModule(k_blit_frag_spv, k_blit_frag_spv_words);
    if (!s_blitVs || !s_blitFs)
    {
        error = "blit shader module creation failed";
        return false;
    }

    {
        // A7p: derive VkDescriptorSetLayout from the host-native Colors resource layout
        // (no GX registers). Equivalent Layouts share this single set-0 DSL.
        NativeShader::Program emptyProg{};
        NativeResource::Layout colorsLayout = NativeResource::FromProgram(emptyProg);
        s_a7pDslLayout = NativeResource::Intern(colorsLayout);
        const bool xfDyn = XfDynamicSsboEnabled();
        VkDescriptorSetLayoutBinding binds[8]{};
        uint32_t bindCount = 0;
        for (uint8_t i = 0; i < colorsLayout.slotCount && i < 8; i++)
        {
            const NativeResource::Slot& sl = colorsLayout.slots[i];
            VkDescriptorSetLayoutBinding& b = binds[bindCount++];
            b.binding = sl.binding;
            b.descriptorCount = sl.count;
            switch (sl.kind)
            {
            case NativeResource::Kind::StorageBuffer:
                // A125: map host StorageBuffer XF slot to STORAGE_BUFFER_DYNAMIC.
                b.descriptorType = xfDyn ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC
                                         : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                break;
            case NativeResource::Kind::UniformBufferDynamic:
                b.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                break;
            case NativeResource::Kind::CombinedImageSampler:
                b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                break;
            }
            b.stageFlags = 0;
            if ((uint8_t)sl.stages & (uint8_t)NativeResource::StageMask::Vertex)
                b.stageFlags |= VK_SHADER_STAGE_VERTEX_BIT;
            if ((uint8_t)sl.stages & (uint8_t)NativeResource::StageMask::Fragment)
                b.stageFlags |= VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        VkDescriptorSetLayoutCreateInfo lci{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
        lci.bindingCount = bindCount;
        lci.pBindings = binds;
        if (pfn_vkCreateDescriptorSetLayout(dev, &lci, nullptr, &s_dsl) != VK_SUCCESS)
        {
            error = "descriptor set layout failed";
            return false;
        }
        VkPipelineLayoutCreateInfo pl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pl.setLayoutCount = 1;
        pl.pSetLayouts = &s_dsl;
        if (pfn_vkCreatePipelineLayout(dev, &pl, nullptr, &s_pipeLayout) != VK_SUCCESS)
        {
            error = "pipeline layout failed";
            return false;
        }
        constexpr uint32_t kDescSets = 32768; // A4d: heavy title frames can exceed 4k draws
        VkDescriptorPoolSize sizes[3] = {
            { xfDyn ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
              kDescSets },
            { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, kDescSets * 2 },
            { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kDescSets * 8 },
        };
        VkDescriptorPoolCreateInfo dpi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
        dpi.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        dpi.maxSets = kDescSets;
        dpi.poolSizeCount = 3;
        dpi.pPoolSizes = sizes;
        if (pfn_vkCreateDescriptorPool(dev, &dpi, nullptr, &s_descPool) != VK_SUCCESS)
        {
            error = "descriptor pool failed";
            return false;
        }
        s_frameDescSets.resize(kDescSets);
        ResetFrameDescriptors();
    }

    ClearLastLookupCaches();
    InitPipelineCacheLocked();
    s_active = true;
    Vk_SetDeviceLostHook([]() {
        FILE* f = std::fopen("out/a147_repro/device_fault/first_loss.txt", "a");
        if (!f) return;
        std::fprintf(f, "frameIdx=%d drawsInCb=%u efb=%ux%u\n", s_frameIdx, s_drawsInCb, s_efbW, s_efbH);
        std::fprintf(f, "lastVp=(%.1f,%.1f,%.1f,%.1f) lastSc=(%d,%d,%d,%d) maxRight=%.1f maxBottom=%.1f vpOver=%u scOver=%u\n",
                     s_a147VpX, s_a147VpY, s_a147VpW, s_a147VpH, s_a147ScX, s_a147ScY, s_a147ScW, s_a147ScH,
                     s_a147MaxRight, s_a147MaxBottom, s_a147VpOver, s_a147ScOver);
        const uint32_t cn = s_a147CopyN < 16 ? s_a147CopyN : 16;
        const uint32_t cs = s_a147CopyN < 16 ? 0 : s_a147CopyN;
        std::fprintf(f, "recent efb copies:\n");
        for (uint32_t i = 0; i < cn; i++)
        {
            const A147CopyRec& c = s_a147Copies[(cs + i) % 16];
            std::fprintf(f, "  copy rw=%u rh=%u src=%u,%u %ux%u half=%u serial=%llu\n",
                         c.rw, c.rh, c.sx, c.sy, c.sw, c.sh, c.half, (unsigned long long)c.serial);
        }
        for (int i = 0; i < kFrames; i++)
        {
            VkResult st = VK_NOT_READY;
            if (s_frames[i].fence && pfn_vkGetFenceStatus)
                st = pfn_vkGetFenceStatus(Vk_GetDevice(), s_frames[i].fence);
            std::fprintf(f, "  slot=%d recording=%d submitted=%d fenceStatus=%d\n",
                         i, s_frames[i].recording ? 1 : 0, s_frameFenceSubmitted[i] ? 1 : 0, (int)st);
        }
        std::fflush(f);
        std::fclose(f);
    });
    s_stats.backendInits++;
    s_deviceLost = false;
    s_frameIdx = 0;
    s_xfUploaded = false;
    s_stagingPos = 0;
    LOG_INFO("vulkan gx: A4e TEV init EFB {}x{} (scale {}) on '{}' — {} embedded SPIR-V (blit)", s_efbW, s_efbH,
             s_scale, Vk_SelectedDeviceName(), s_stats.shaderModules);
    return true;
}

static void DestroyOpaqueAlphaPass()
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return;
    for (auto fb : s_opaqueFbs)
        if (fb) pfn_vkDestroyFramebuffer(dev, fb, nullptr);
    for (auto v : s_opaqueViews)
        if (v) pfn_vkDestroyImageView(dev, v, nullptr);
    s_opaqueFbs.clear();
    s_opaqueViews.clear();
    s_opaqueFbW = s_opaqueFbH = 0;
    s_opaqueFbFmt = VK_FORMAT_UNDEFINED;
    s_opaqueSwapchainGen = 0;
    if (s_opaquePipe) pfn_vkDestroyPipeline(dev, s_opaquePipe, nullptr);
    s_opaquePipe = VK_NULL_HANDLE;
    if (s_opaqueLayout) pfn_vkDestroyPipelineLayout(dev, s_opaqueLayout, nullptr);
    s_opaqueLayout = VK_NULL_HANDLE;
    if (s_opaquePass) pfn_vkDestroyRenderPass(dev, s_opaquePass, nullptr);
    s_opaquePass = VK_NULL_HANDLE;
    if (s_opaqueVs) pfn_vkDestroyShaderModule(dev, s_opaqueVs, nullptr);
    if (s_opaqueFs) pfn_vkDestroyShaderModule(dev, s_opaqueFs, nullptr);
    s_opaqueVs = s_opaqueFs = VK_NULL_HANDLE;
}

static bool EnsureOpaqueAlphaPass(std::string& error)
{
    VkDevice dev = Vk_GetDevice();
    if (!dev) return false;
    const VkExtent2D ext = Vk_GetSwapchainExtent();
    const VkFormat fmt = Vk_GetSwapchainFormat();
    const uint64_t gen = Vk_SwapchainGeneration();
    // A7y: rebuild when swapchain images are replaced even if extent/format match
    // (SUBOPTIMAL/fullscreen recreate left stale image views → alpha stay 0 → black FS).
    if (s_opaquePipe && s_opaquePass && s_opaqueFbs.size() == Vk_GetSwapchainImageCount() &&
        s_opaqueFbW == ext.width && s_opaqueFbH == ext.height && s_opaqueFbFmt == fmt &&
        s_opaqueSwapchainGen == gen)
        return true;

    DestroyOpaqueAlphaPass();

    static const char* kOpaqueVert = R"(#version 450
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
    static const char* kOpaqueFrag = R"(#version 450
layout(location=0) out vec4 outColor;
void main() { outColor = vec4(0.0, 0.0, 0.0, 1.0); }
)";
    std::vector<uint32_t> vspv, fspv;
    if (!VkSpv_CompileGlsl(kOpaqueVert, "vert", vspv, error) ||
        !VkSpv_CompileGlsl(kOpaqueFrag, "frag", fspv, error))
    {
        error = "opaque-alpha SPIR-V compile failed: " + error;
        return false;
    }
    s_opaqueVs = MakeModule(vspv.data(), (uint32_t)vspv.size());
    s_opaqueFs = MakeModule(fspv.data(), (uint32_t)fspv.size());
    if (!s_opaqueVs || !s_opaqueFs)
    {
        error = "opaque-alpha shader modules failed";
        return false;
    }

    VkAttachmentDescription att{};
    att.format = fmt;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    VkAttachmentReference cref{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &cref;
    VkRenderPassCreateInfo rpci{ VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO };
    rpci.attachmentCount = 1;
    rpci.pAttachments = &att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    if (pfn_vkCreateRenderPass(dev, &rpci, nullptr, &s_opaquePass) != VK_SUCCESS)
    {
        error = "opaque-alpha render pass failed";
        return false;
    }
    VkPipelineLayoutCreateInfo plci{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    if (pfn_vkCreatePipelineLayout(dev, &plci, nullptr, &s_opaqueLayout) != VK_SUCCESS)
    {
        error = "opaque-alpha pipeline layout failed";
        return false;
    }

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = s_opaqueVs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = s_opaqueFs;
    stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.f;
    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState ba{};
    // Write alpha only — preserve RGB from the XFB blit.
    ba.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    ba.blendEnable = VK_FALSE;
    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    VkDynamicState dynStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynStates;
    VkGraphicsPipelineCreateInfo gp{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.stageCount = 2;
    gp.pStages = stages;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dyn;
    gp.layout = s_opaqueLayout;
    gp.renderPass = s_opaquePass;
    if (pfn_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &s_opaquePipe) != VK_SUCCESS)
    {
        error = "opaque-alpha pipeline failed";
        return false;
    }

    const uint32_t n = Vk_GetSwapchainImageCount();
    s_opaqueViews.resize(n);
    s_opaqueFbs.resize(n);
    for (uint32_t i = 0; i < n; i++)
    {
        VkImageViewCreateInfo vi2{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi2.image = Vk_GetSwapchainImage(i);
        vi2.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi2.format = fmt;
        vi2.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi2.subresourceRange.levelCount = 1;
        vi2.subresourceRange.layerCount = 1;
        if (pfn_vkCreateImageView(dev, &vi2, nullptr, &s_opaqueViews[i]) != VK_SUCCESS)
        {
            error = "opaque-alpha image view failed";
            return false;
        }
        VkFramebufferCreateInfo fi{ VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO };
        fi.renderPass = s_opaquePass;
        fi.attachmentCount = 1;
        fi.pAttachments = &s_opaqueViews[i];
        fi.width = ext.width;
        fi.height = ext.height;
        fi.layers = 1;
        if (pfn_vkCreateFramebuffer(dev, &fi, nullptr, &s_opaqueFbs[i]) != VK_SUCCESS)
        {
            error = "opaque-alpha framebuffer failed";
            return false;
        }
    }
    s_opaqueFbW = ext.width;
    s_opaqueFbH = ext.height;
    s_opaqueFbFmt = fmt;
    s_opaqueSwapchainGen = gen;
    LOG_INFO("vulkan: A7y opaque-alpha present pass ready ({}x{}, format={}, gen={}, compositeAlpha=0x{:x})",
             ext.width, ext.height, (int)fmt, gen, (unsigned)Vk_SwapchainCompositeAlpha());
    return true;
}

static void RecordOpaqueAlpha(VkCommandBuffer cmd, uint32_t imageIndex, uint32_t w, uint32_t h)
{
    if (!s_opaquePipe || imageIndex >= s_opaqueFbs.size() || !s_opaqueFbs[imageIndex]) return;
    VkRenderPassBeginInfo rpbi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = s_opaquePass;
    rpbi.framebuffer = s_opaqueFbs[imageIndex];
    rpbi.renderArea.extent = { w, h };
    pfn_vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    pfn_vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_opaquePipe);
    VkViewport vp{};
    vp.width = (float)w;
    vp.height = (float)h;
    vp.minDepth = 0.f;
    vp.maxDepth = 1.f;
    VkRect2D sc{ { 0, 0 }, { w, h } };
    pfn_vkCmdSetViewport(cmd, 0, 1, &vp);
    pfn_vkCmdSetScissor(cmd, 0, 1, &sc);
    pfn_vkCmdDraw(cmd, 3, 1, 0, 0);
    pfn_vkCmdEndRenderPass(cmd);
}

// A7z: unmistakable present diagnostics. SCR_A7Z_DIAG=solid|markers|guest_stamp
// solid   — replace XFB with opaque magenta fill of the full swapchain
// markers — paint 96² RGB corner blocks + centre cyan after blit (proves drawable extent)
// guest_stamp — blit XFB unscaled into top-left 640×480 (documents the failure shape)
static int A7zDiagMode()
{
    static int s_mode = -2; // -2 uninit, 0 off, 1 solid, 2 markers, 3 guest_stamp
    if (s_mode != -2) return s_mode;
    const char* e = std::getenv("SCR_A7Z_DIAG");
    if (!e || !e[0]) s_mode = 0;
    else if (std::strcmp(e, "solid") == 0) s_mode = 1;
    else if (std::strcmp(e, "markers") == 0) s_mode = 2;
    else if (std::strcmp(e, "guest_stamp") == 0) s_mode = 3;
    else s_mode = 0;
    if (s_mode)
        LOG_INFO("A7z diag: mode={} (solid=1 markers=2 guest_stamp=3)", s_mode);
    return s_mode;
}

static void RecordA7zCornerMarkers(VkCommandBuffer cmd, uint32_t imageIndex, uint32_t w, uint32_t h)
{
    if (!s_opaquePass || imageIndex >= s_opaqueFbs.size() || !s_opaqueFbs[imageIndex] || w < 8 || h < 8)
        return;
    auto clearAtt = LoadDev<PFN_vkCmdClearAttachments>("vkCmdClearAttachments");
    if (!clearAtt) return;
    VkRenderPassBeginInfo rpbi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rpbi.renderPass = s_opaquePass;
    rpbi.framebuffer = s_opaqueFbs[imageIndex];
    rpbi.renderArea.extent = { w, h };
    pfn_vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);
    const uint32_t m = std::min(96u, std::min(w, h) / 4u);
    struct Spec
    {
        int32_t x, y;
        float r, g, b;
    };
    const Spec specs[] = {
        { 0, 0, 1.f, 0.f, 0.f },                                         // TL red
        { (int32_t)(w - m), 0, 0.f, 1.f, 0.f },                           // TR green
        { 0, (int32_t)(h - m), 0.f, 0.f, 1.f },                           // BL blue
        { (int32_t)(w - m), (int32_t)(h - m), 1.f, 1.f, 0.f },             // BR yellow
        { (int32_t)(w / 2 - (int)m / 2), (int32_t)(h / 2 - (int)m / 2), 0.f, 1.f, 1.f }, // centre cyan
    };
    for (const auto& s : specs)
    {
        VkClearAttachment ca{};
        ca.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ca.colorAttachment = 0;
        ca.clearValue.color.float32[0] = s.r;
        ca.clearValue.color.float32[1] = s.g;
        ca.clearValue.color.float32[2] = s.b;
        ca.clearValue.color.float32[3] = 1.f;
        VkClearRect cr{};
        cr.rect.offset = { s.x, s.y };
        cr.rect.extent = { m, m };
        cr.layerCount = 1;
        clearAtt(cmd, 1, &ca, 1, &cr);
    }
    pfn_vkCmdEndRenderPass(cmd);
}

void VkGx_Shutdown()
{
    std::lock_guard lk(s_mu);
    if (!s_active) return;
    // A7q: drain GPU work, then destroy deferred retire queues before live caches.
    Vk_DeviceWaitIdle();
    s_stats.shutdownDrains++;
    RetireEfbCopyEntries();
    DestroyCopyUtil();
    VkDevice dev = Vk_GetDevice();
    ClearLastLookupCaches();
    for (auto& kv : s_pipes)
        if (kv.second) pfn_vkDestroyPipeline(dev, kv.second, nullptr);
    s_pipes.clear();
    DestroyPipelineCacheLocked();
    if (s_blitPipe) pfn_vkDestroyPipeline(dev, s_blitPipe, nullptr);
    s_blitPipe = VK_NULL_HANDLE;
    DestroyOpaqueAlphaPass();
    for (auto& kv : s_texCache)
        DestroyImg(kv.second.img);
    s_texCache.clear();
    DestroyImg(s_whiteTex);
    // A7t: drop attachment binds + published resources before destroying images.
    ClearAttachmentBackendBinds();
    NativeRenderTarget::ClearPrimary();
    DestroyImg(s_efbColor);
    DestroyImg(s_efbDepth);
    DestroyBuf(s_xfBuf);
    DestroyBuf(s_vsUbo);
    DestroyBuf(s_psUbo);
    DestroyBuf(s_dynUbo);
    DestroyBuf(s_staging);
    for (int i = 0; i < kFrames; i++)
    {
        DestroyBuf(s_frames[i].vb);
        DestroyBuf(s_frames[i].ib);
        if (s_frames[i].fence) pfn_vkDestroyFence(dev, s_frames[i].fence, nullptr);
        s_frames[i] = {};
    }
    if (s_efbFb) pfn_vkDestroyFramebuffer(dev, s_efbFb, nullptr);
    if (s_efbPass) pfn_vkDestroyRenderPass(dev, s_efbPass, nullptr);
    if (s_descPool) pfn_vkDestroyDescriptorPool(dev, s_descPool, nullptr);
    if (s_pipeLayout) pfn_vkDestroyPipelineLayout(dev, s_pipeLayout, nullptr);
    if (s_dsl) pfn_vkDestroyDescriptorSetLayout(dev, s_dsl, nullptr);
    s_a7pDslLayout = nullptr;
    for (auto& kv : s_vsModuleCache)
        if (kv.second) pfn_vkDestroyShaderModule(dev, kv.second, nullptr);
    s_vsModuleCache.clear();
    for (auto& kv : s_fsModuleCache)
        if (kv.second) pfn_vkDestroyShaderModule(dev, kv.second, nullptr);
    s_fsModuleCache.clear();
    if (s_blitVs) pfn_vkDestroyShaderModule(dev, s_blitVs, nullptr);
    if (s_blitFs) pfn_vkDestroyShaderModule(dev, s_blitFs, nullptr);
    for (auto& kv : s_samplerCache)
        if (kv.second) pfn_vkDestroySampler(dev, kv.second, nullptr);
    s_samplerCache.clear();
    if (s_sampNearest) pfn_vkDestroySampler(dev, s_sampNearest, nullptr);
    if (s_sampLinear) pfn_vkDestroySampler(dev, s_sampLinear, nullptr);
    if (s_pool) pfn_vkDestroyCommandPool(dev, s_pool, nullptr);
    s_efbFb = VK_NULL_HANDLE;
    s_efbPass = VK_NULL_HANDLE;
    s_descPool = VK_NULL_HANDLE;
    s_pipeLayout = VK_NULL_HANDLE;
    s_dsl = VK_NULL_HANDLE;
    s_blitVs = s_blitFs = VK_NULL_HANDLE;
    s_sampNearest = s_sampLinear = VK_NULL_HANDLE;
    s_pool = VK_NULL_HANDLE;
    if (s_efbReadySem)
    {
        pfn_vkDestroySemaphore(dev, s_efbReadySem, nullptr);
        s_efbReadySem = VK_NULL_HANDLE;
    }
    s_efbReadySemPending = false;
    if (s_tsPool)
    {
        pfn_vkDestroyQueryPool(dev, s_tsPool, nullptr);
        s_tsPool = VK_NULL_HANDLE;
    }
    s_gpuTs = 0;
    s_presentCmd = VK_NULL_HANDLE;
    s_presentCbInFlight = false;
    s_descCache.clear();
    s_frameDescSets.clear();
    s_descCursor = 0;
    s_lastSubmittedSlot = -1;          // fences are gone; nothing left to wait on
    s_samplerResetPending.store(false); // sampler cache was destroyed above
    s_dynUboPos = 0;
    s_xfRingPos = 0;
    s_xfBindOffset = 0;
    s_xfUploaded = false;
    s_xfLastHash = 0;
    s_xfLastOff = 0;
    s_xfLastBytes = 0;
    s_xfLastGen = 0;
    s_xfPrevBindOff = ~0ull;
    s_deviceLost = false;
    s_active = false;
}

bool VkGx_IsActive() { return s_active; }

bool VkGx_DrawOptEnabled() { return DrawOptEnabled(); }

bool VkGx_GeomStreamOptEnabled() { return GeomStreamOptEnabled(); }
bool VkGx_XfRingOptEnabled() { return XfRingOptEnabled(); }
bool VkGx_XfUploadOptEnabled() { return XfUploadOptEnabled(); }
bool VkGx_XfDirtyPatchEnabled() { return XfDirtyPatchEnabled(); }
void VkGx_LogA130Stats(const char* tag)
{
    LOG_INFO("A130-{}: patchUp={} patchMiB={:.1f} fullShadow={} hostCopyMiB={:.1f} memcpyMs={:.1f} "
             "xfMs={:.1f} up={} upMiB={:.1f} dirtyPatch={}",
             tag ? tag : "stats", s_stats.xfShadowPatchUploads,
             s_stats.xfShadowPatchBytes / (1024.0 * 1024.0), s_stats.xfShadowFullCopies,
             s_stats.xfHostCopyBytes / (1024.0 * 1024.0), s_stats.xfMemcpyNs / 1e6,
             s_stats.drawXfNs / 1e6, s_stats.xfUploads, s_stats.xfBytesUploaded / (1024.0 * 1024.0),
             XfDirtyPatchEnabled() ? 1 : 0);
}
bool VkGx_GeomMemcpyEnabled() { return GeomMemcpyEnabled(); }
void VkGx_LogA131Stats(const char* tag)
{
    LOG_INFO("A131-{}: geomMemcpy={} vbCopyMs={:.1f} ibCopyMs={:.1f} copyMs={:.1f} drawMs={:.1f} "
             "copySmall={} copyLarge={} maxCopy={}",
             tag ? tag : "stats", GeomMemcpyEnabled() ? 1 : 0, s_stats.geomVbCopyNs / 1e6,
             s_stats.geomIbCopyNs / 1e6, s_stats.drawCopyNs / 1e6, s_stats.drawEntryNs / 1e6,
             s_stats.geomCopySmall, s_stats.geomCopyLarge, s_stats.geomMaxCopy);
}
bool VkGx_GeomBaseBindEnabled() { return GeomBaseBindEnabled(); }
void VkGx_LogA132Stats(const char* tag)
{
    LOG_INFO("A132-{}: geomBaseBind={} vbSkip={} ibSkip={} vbBase={} ibBase={} fallback={} "
             "recMs={:.1f} drawMs={:.1f}",
             tag ? tag : "stats", GeomBaseBindEnabled() ? 1 : 0, s_stats.bindVbSkip, s_stats.bindIbSkip,
             s_stats.bindVbBase, s_stats.bindIbBase, s_stats.geomBaseBindFallback,
             s_stats.drawRecordNsEx / 1e6, s_stats.drawEntryNs / 1e6);
}
bool VkGx_ShaderPipeOptEnabled() { return ShaderPipeOptEnabled(); }
bool VkGx_GeomCopyOptEnabled() { return GeomCopyOptEnabled(); }
bool VkGx_ShaderLookupOptEnabled() { return ShaderLookupOptEnabled(); }
bool VkGx_PipelineCacheOptEnabled() { return PipelineCacheOptEnabled(); }

enum class FlushReason : uint8_t { Geom = 0, Xf = 1, Desc = 2 };

bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error)
{
    if (cmd.schemaVersion != 1 || !cmd.sealed)
    {
        error = "VkGx_ExecuteFrameCommand: unsealed command";
        return false;
    }
    if (!NativeRender::ValidateCommand(cmd, &error)) return false;

    switch (cmd.kind)
    {
    case NativeRender::CmdKind::Draw:
    {
        if (!cmd.draw)
        {
            error = "VkGx_ExecuteFrameCommand: draw payload missing";
            return false;
        }
        // Re-enter DrawPacket (takes s_mu). Drop any outer lock by calling unlocked path…
        return VkGx_DrawPacket(*cmd.draw, error);
    }
    case NativeRender::CmdKind::Clear:
    {
        if (!cmd.clear.clearColor && !cmd.clear.clearDepth) return true;
        if (s_active)
        {
            Img* color = nullptr;
            Img* depth = nullptr;
            if (!ResolveSealedTargetAttachments(cmd.clear.target, "clear", color, depth, error))
                return false;
            // Single-EFB: resolved attachments must be the live EFB images.
            if (color != &s_efbColor || (depth && depth != &s_efbDepth))
            {
                error = "vulkan: clear attachment resolve mismatch";
                return false;
            }
        }
        return VkGx_ClearEfb(cmd.clear.x0, cmd.clear.y0, cmd.clear.x1, cmd.clear.y1,
                             cmd.clear.color[0], cmd.clear.color[1], cmd.clear.color[2],
                             cmd.clear.color[3], cmd.clear.depth, cmd.clear.clearColor,
                             cmd.clear.clearDepth, error);
    }
    case NativeRender::CmdKind::EfbCopy:
    {
        if (s_active)
        {
            Img* color = nullptr;
            Img* depth = nullptr;
            if (!ResolveSealedTargetAttachments(cmd.efb.sourceTarget, "efb-copy", color, depth, error))
                return false;
            if (color != &s_efbColor || (depth && depth != &s_efbDepth))
            {
                error = "vulkan: efb-copy attachment resolve mismatch";
                return false;
            }
        }
        return VkGx_CopyEfbToTexture(cmd.efb, error);
    }
    case NativeRender::CmdKind::XfbPresent:
        return VkGx_PresentXfb(cmd.xfb.sx, cmd.xfb.sy, cmd.xfb.sw, cmd.xfb.sh, error);
    default:
        error = "VkGx_ExecuteFrameCommand: unknown kind";
        return false;
    }
}

bool VkGx_ExecuteFrame(const NativeRender::Frame& frame, std::string& error)
{
    if (frame.schemaVersion != 1 || !frame.sealed)
    {
        error = "VkGx_ExecuteFrame: frame not sealed";
        return false;
    }
    for (const NativeRender::FrameCommand& cmd : frame.cmds)
    {
        if (cmd.kind == NativeRender::CmdKind::Draw && !cmd.draw)
        {
            // Draw payloads are live only during Sync Record→Execute; sealed history
            // retains identities only. Skip replay of draw markers.
            continue;
        }
        if (!VkGx_ExecuteFrameCommand(cmd, error)) return false;
    }
    return true;
}

// A163: fill sh/tex/pipe from CB sticky when sealed Program*/Pipeline* match last draw.
static bool TryGeomOnlySticky(const NativeDrawPacket& packet, uint64_t& vsHash, uint64_t& psHash,
                              VkShaderModule& vsMod, VkShaderModule& fsMod, VkPipeline& pipe,
                              VkImageView texViews[8], VkSampler texSamps[8])
{
    if (!GeomOnlyDrawEnabled()) return false;
    if (!DrawOptEnabled() || !ShaderPipeOptEnabled() || !VkTextureOptEnabled()) return false;
    if (!s_stickyShValid || !s_stickyPipeValid || !s_stickyVsMod || !s_stickyFsMod || !s_stickyPipeObj)
        return false;
    if (!packet.shader || !packet.pipeline) return false;
    // A174: require same Program* (modules); pipeline identity is stickyPipeKey value
    // (pointer to Description may differ across seal while value matches).
    if (packet.shader != s_a163LastShader) return false;
    if (*packet.pipeline != s_stickyPipeKey) return false;

    const uint32_t mapMask =
        packet.resourceBindings.sealed ? packet.resourceBindings.usedMaps : packet.usedMaps;
    for (int i = 0; i < 8; i++)
    {
        if (!(mapMask & (1u << i)))
        {
            texViews[i] = s_whiteTex.view;
            texSamps[i] = s_sampNearest;
            continue;
        }
        const GfxTexBind& tb = packet.tex[i];
        // A174: EFB copies still force full resolve. contentHash==0 is common on TR
        // and previously made geomOnlyHit stay 0 forever — allow key+sampler sticky.
        if (tb.efbCopyAddr) return false;
        const uint32_t sampKey = SamplerCacheKey(tb);
        if (!s_stickyTex[i].valid || s_stickyTex[i].key != tb.key ||
            (tb.contentHash != 0 && s_stickyTex[i].contentHash != 0 &&
             s_stickyTex[i].contentHash != tb.contentHash) ||
            !StickySamplerMatches(s_stickyTex[i], tb, sampKey))
            return false;
        texViews[i] = s_stickyTex[i].view;
        texSamps[i] = s_stickyTex[i].samp;
    }
    vsHash = s_stickyVsHash;
    psHash = s_stickyPsHash;
    vsMod = s_stickyVsMod;
    fsMod = s_stickyFsMod;
    pipe = s_stickyPipeObj;
    return true;
}

bool VkGx_DrawIndexedImmediate(const NativeDrawPacket& packet, std::string& error)
{
    // A181: named DX11-parity entry — sticky binds / geom upload / DrawIndexed live here via
    // DrawPacket. Callers skip NativeDrawPacket Assemble/Record; packet must already carry
    // sealed pipeline/shader/RT + live verts/indices/XF (thin shell or Assemble).
    return VkGx_DrawPacket(packet, error);
}

bool VkGx_DrawPacket(const NativeDrawPacket& packet, std::string& error)
{
    std::lock_guard lk(s_mu);
    const uint64_t tDraw0 = MonoNs();
    if (!s_active || !packet.indices || packet.indexCount == 0) return true;
    if (!packet.sealed || packet.schemaVersion != 1)
    {
        VkGx_NoteUnsupported("unsealed-draw-packet");
        return true;
    }
    if (!packet.hasShaderKeys)
    {
        VkGx_NoteUnsupported("missing-shader-keys");
        return true;
    }
    // A7j: sealed native draw command required (topology + index ranges).
    if (!packet.draw || packet.draw->schemaVersion != 1 || !packet.draw->indexed)
    {
        VkGx_NoteUnsupported("missing-native-draw-command");
        return true;
    }
    const NativeDraw::Command& draw = *packet.draw;
    if (draw.indexCount != packet.indexCount || draw.vertexCount != packet.vertCount ||
        draw.indexType != NativeDraw::IndexType::U32)
    {
        VkGx_NoteUnsupported("native-draw-mismatch");
        return true;
    }
    // A7k: sealed native pipeline identity required.
    if (!packet.pipeline || packet.pipeline->schemaVersion != 3)
    {
        VkGx_NoteUnsupported("missing-native-pipeline");
        return true;
    }
    // A7t: sealed render-target with exact retained colour/depth attachments.
    if (!packet.renderTarget || !packet.renderTarget->sealed)
    {
        VkGx_NoteUnsupported("missing-native-render-target");
        return true;
    }
    {
        Img* color = nullptr;
        Img* depth = nullptr;
        if (!ResolveSealedTargetAttachments(packet.renderTarget, "draw", color, depth, error))
            return false;
        if (color != &s_efbColor || (depth && depth != &s_efbDepth))
        {
            error = "vulkan: draw attachment resolve mismatch";
            return false;
        }
    }
    if (packet.pipeline->colorFormat != packet.renderTarget->compat.colorFormat ||
        packet.pipeline->depthFormat != packet.renderTarget->compat.depthFormat ||
        packet.pipeline->sampleCount != packet.renderTarget->compat.sampleCount)
    {
        error = "vulkan: pipeline attachment formats disagree with sealed target";
        return false;
    }
    if (s_deviceLost)
    {
        error = "vulkan device previously lost";
        return false; // caller may log; latch prevents further GPU work
    }

    // A7u: stride from sealed packet / layout only (no HostVertex / GX loader).
    const uint32_t vstride = packet.layout ? packet.layout->stride
                                   : (packet.vertStride ? packet.vertStride : 0u);
    if (!vstride)
    {
        error = "vulkan: draw packet missing vertex stride";
        return false;
    }
    if (packet.vertCount && !packet.layout)
    {
        VkGx_NoteUnsupported("missing-native-vertex-layout");
        return true;
    }
    const VkDeviceSize vbytes = (VkDeviceSize)draw.vertexByteSize
                                    ? (VkDeviceSize)draw.vertexByteSize
                                    : (VkDeviceSize)packet.vertCount * (VkDeviceSize)vstride;
    const VkDeviceSize ibytes = (VkDeviceSize)draw.indexByteSize
                                    ? (VkDeviceSize)draw.indexByteSize
                                    : (VkDeviceSize)packet.indexCount * sizeof(uint32_t);
    if (vbytes > s_arenaBytes || ibytes > s_arenaBytes)
    {
        error = "draw exceeds per-frame ring capacity";
        return false;
    }

    VkShaderModule vsMod = VK_NULL_HANDLE, fsMod = VK_NULL_HANDLE;
    uint64_t vsHash = 0, psHash = 0;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkImageView texViews[8]{};
    VkSampler texSamps[8]{};
    const bool a5oSh = ShaderPipeOptEnabled();
    const bool a5pLook = ShaderLookupOptEnabled();
    bool geomOnly = false;
    // A87: identity from sealed NativeShader IR (GX keys are not hashed on the Vulkan path).
    // Missing IR matches pre-A87 FromGxKeys failure (a7fFail) — skip draw quietly (keep unsup=0).
    if (!packet.shader && !GxShaderFallbackAllowed())
    {
        s_stats.a87MissingIrSkip++;
        return true;
    }
    // A163: when CB sticky sh/tex/pipe already match this sealed Program*/Pipeline*, skip
    // resolve — jump to XF/desc/geom/DrawIndexed (DX11-like warm Flush).
    if (TryGeomOnlySticky(packet, vsHash, psHash, vsMod, fsMod, pipe, texViews, texSamps))
    {
        s_stats.geomOnlyHit++;
        geomOnly = true;
    }
    else
    {
        s_stats.geomOnlyMiss++;
        const uint64_t tSh0 = MonoNs();
        bool shResolved = false;
        {
            const uint64_t tHash0 = MonoNs();
            if (packet.shader)
            {
                // A119: interned Program* is immutable — reuse last vs/ps FNV when pointer matches.
                const uint64_t hitsBefore = s_irHashCache.hits;
                const uint64_t missBefore = s_irHashCache.misses;
                NativeShader::ResolveVsPsHashes(packet.shader, vsHash, psHash, s_irHashCache,
                                                VkExecOptEnabled());
                if (s_irHashCache.hits > hitsBefore) s_stats.shIrPtrHashSkip++;
                if (s_irHashCache.misses > missBefore) s_stats.shIrPtrHashMiss++;
            }
            else
            {
                s_irHashCache = {};
                vsHash = HashKeyBytes(&packet.vsKey, sizeof(packet.vsKey));
                psHash = HashKeyBytes(&packet.psKey, sizeof(packet.psKey));
            }
            s_stats.shKeyHashNs += MonoNs() - tHash0;
        }
        if (a5pLook && s_lastShKeyValid && vsHash == s_lastVsHash && psHash == s_lastPsHash &&
            s_lastVsMod && s_lastFsMod)
        {
            s_stats.shKeyCmpNs += 0; // hash compare already paid above
            vsMod = s_lastVsMod;
            fsMod = s_lastFsMod;
            s_stats.shHashSkip++;
            s_stats.shaderCacheHits += 2;
            shResolved = true;
            if (a5oSh)
            {
                s_stickyVsHash = vsHash;
                s_stickyPsHash = psHash;
                s_stickyVsMod = vsMod;
                s_stickyFsMod = fsMod;
                s_stickyShValid = true;
                s_stats.shStickyHit++;
            }
        }
        if (!shResolved)
        {
            if (a5oSh && s_stickyShValid && vsHash == s_stickyVsHash && psHash == s_stickyPsHash)
            {
                vsMod = s_stickyVsMod;
                fsMod = s_stickyFsMod;
                s_stats.shStickyHit++;
                s_stats.shaderCacheHits += 2;
                shResolved = true;
            }
            else if (a5pLook && FindLastShadersByHash(vsHash, psHash, vsMod, fsMod))
            {
                s_stats.shLastHit++;
                s_stats.shaderCacheHits += 2;
                shResolved = true;
                if (a5oSh) s_stats.shStickyMiss++;
            }
            else
            {
                if (a5oSh) s_stats.shStickyMiss++;
                if (a5pLook) s_stats.shLastMiss++;
                if (!GetOrCreateShaderModules(packet.vsKey, packet.psKey, vsMod, fsMod, error, vsHash,
                                              psHash, packet.shader))
                    return true; // skip draw on compile failure
                shResolved = true;
            }
            if (a5oSh && shResolved && vsMod && fsMod)
            {
                s_stickyVsHash = vsHash;
                s_stickyPsHash = psHash;
                s_stickyVsMod = vsMod;
                s_stickyFsMod = fsMod;
                s_stickyShValid = true;
            }
        }
        if (a5pLook && vsMod && fsMod)
            RememberLastShaders(vsHash, psHash, vsMod, fsMod);
        (void)vsMod;
        (void)fsMod;
        s_stats.drawShaderNs += MonoNs() - tSh0;
    }

    auto align = [](VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; };
    static int s_xfDedup = -1;
    if (s_xfDedup < 0)
    {
        const char* e = std::getenv("SCR_A4M_XF_DEDUP");
        s_xfDedup = (!e || (e[0] && e[0] != '0')) ? 1 : 0; // default on
    }
    auto uploadXfSlot = [&](const NativeDrawPacket& b, std::string& err) -> bool {
        s_stats.xfSlotLookups++;
        const uint32_t floatN =
            std::min(b.xfFloatCount ? b.xfFloatCount : kXfFloatCount, (uint32_t)(kXfSlotBytes / sizeof(float)));
        const size_t n = (size_t)floatN * sizeof(float);
        const bool a5n = XfUploadOptEnabled();
        uint64_t sourceHash = 0;
        bool haveSourceHash = false;
        // A4m/A4n: reuse last ring slot when XF payload is byte-identical.
        // A5n: when dirty-range metadata is valid, exact-compare only that range (all production
        // float writers go through MarkXfDirtyRange). Hash alone never decides equality.
        if (s_xfDedup && s_xfUploaded && b.xfmem && n == s_xfLastBytes && n > 0)
        {
            const bool rangeOk = b.xfDirtyEnd > b.xfDirtyBegin && b.xfDirtyEnd <= floatN;
            if (a5n && rangeOk)
            {
                // Fast reject: only the dirty union can have changed *if* every writer marked.
                // On range equality, still require a full exact compare before reuse — never
                // treat dirty-range match alone as proof (incomplete marks must not corrupt XF).
                const size_t offB = (size_t)b.xfDirtyBegin * sizeof(float);
                const size_t nb = (size_t)(b.xfDirtyEnd - b.xfDirtyBegin) * sizeof(float);
                const uint64_t tc0 = MonoNs();
                const int rangeCmp = std::memcmp((const uint8_t*)b.xfmem + offB, s_xfLastCpu + offB, nb);
                s_stats.xfMemcmpNs += MonoNs() - tc0;
                s_stats.xfMemcmpCalls++;
                s_stats.xfMemcmpBytes += nb;
                if (rangeCmp != 0)
                {
                    s_stats.xfDirtyRangeMisses++;
                    // Known miss — fall through to full-slot memcpy without a pre-copy hash.
                }
                else
                {
                    const uint64_t tc1 = MonoNs();
                    const int fullCmp = std::memcmp(b.xfmem, s_xfLastCpu, n);
                    s_stats.xfMemcmpNs += MonoNs() - tc1;
                    s_stats.xfMemcmpCalls++;
                    s_stats.xfMemcmpBytes += n;
                    if (fullCmp == 0)
                    {
                        s_xfBindOffset = s_xfLastOff;
                        s_xfLastGen = b.xfGeneration;
                        s_stats.xfDedupHits++;
                        s_stats.xfDirtyRangeHits++;
                        s_stats.xfSlotReuse++;
                        s_stats.xfBytesAvoided += n;
                        s_stats.xfGenRecorded = s_xfLastGen;
                        return true;
                    }
                    // Range matched but full payload differed — writer missed a mark; upload.
                    s_stats.xfDirtyRangeMisses++;
                    s_stats.xfFullCompareFallbacks++;
                }
            }
            else if (a5n)
            {
                // Ambiguous/invalid dirty range: exact full compare only (no hash).
                s_stats.xfFullCompareFallbacks++;
                const uint64_t tc0 = MonoNs();
                const int cmp = std::memcmp(b.xfmem, s_xfLastCpu, n);
                s_stats.xfMemcmpNs += MonoNs() - tc0;
                s_stats.xfMemcmpCalls++;
                s_stats.xfMemcmpBytes += n;
                if (cmp == 0)
                {
                    s_xfBindOffset = s_xfLastOff;
                    s_xfLastGen = b.xfGeneration;
                    s_stats.xfDedupHits++;
                    s_stats.xfSlotReuse++;
                    s_stats.xfBytesAvoided += n;
                    s_stats.xfGenRecorded = s_xfLastGen;
                    return true;
                }
            }
            else
            {
                // A4n: hash + exact memcmp; hash alone never decides equality.
                const uint64_t th0 = MonoNs();
                sourceHash = Hash64Bytes(b.xfmem, n);
                s_stats.xfHashNs += MonoNs() - th0;
                s_stats.xfHashCalls++;
                s_stats.xfHashBytes += n;
                haveSourceHash = true;
                if (sourceHash == s_xfLastHash)
                {
                    const uint64_t tc0 = MonoNs();
                    const int cmp = std::memcmp(b.xfmem, s_xfLastCpu, n);
                    s_stats.xfMemcmpNs += MonoNs() - tc0;
                    s_stats.xfMemcmpCalls++;
                    s_stats.xfMemcmpBytes += n;
                    if (cmp == 0)
                    {
                        s_xfBindOffset = s_xfLastOff;
                        s_xfLastGen = b.xfGeneration;
                        s_stats.xfDedupHits++;
                        s_stats.xfSlotReuse++;
                        s_stats.xfBytesAvoided += n;
                        s_stats.xfGenRecorded = s_xfLastGen;
                        return true;
                    }
                }
            }
        }
        const uint64_t tSel0 = MonoNs();
        const VkDeviceSize off = align(s_xfRingPos, kXfSlotBytes);
        if (off + kXfSlotBytes > s_xfBuf.size)
        {
            s_stats.xfPrepNs += MonoNs() - tSel0;
            err = "xf ring exhausted (flush required)";
            return false;
        }
        uint8_t* dst = (uint8_t*)s_xfBuf.mapped + off;
        s_stats.xfPrepNs += MonoNs() - tSel0;
        const uint64_t tm0 = MonoNs();
        // New ring version must be a complete GPU-visible snapshot (cannot patch in-place while
        // prior draws reference the previous slot). GPU slot is always copied from authoritative
        // xfmem[0..floatN). A130: when A5n dirty metadata is valid and a prior shadow exists,
        // refresh s_xfLastCpu via dirty-range patch instead of a second full memcpy (dedup shadow
        // only — never a substitute for the GPU slot copy). A4n: copy 0x680 floats then zero the
        // remainder of the 16 KiB slot so descriptor-range reads past the payload are defined.
        if (b.xfmem)
        {
            memcpy(dst, b.xfmem, n);
            s_stats.xfHostCopyBytes += n;
            const bool rangeOk = b.xfDirtyEnd > b.xfDirtyBegin && b.xfDirtyEnd <= floatN;
            // Always refresh the whole shadow (the A130 dirty-range patch is gone). A dirty
            // range only covers changes since the previous batch. When a batch is dropped
            // before its upload (missing IR, compile failure, seal failure), its range is
            // lost, a range-only patch leaves the shadow different from the GPU slot, and the
            // dedup compares above would then reuse a slot holding the wrong matrices.
            memcpy(s_xfLastCpu, b.xfmem, n);
            s_stats.xfHostCopyBytes += n;
            s_stats.xfShadowFullCopies++;
            if (n < kXfSlotBytes)
                memset(s_xfLastCpu + n, 0, (size_t)(kXfSlotBytes - n));
            if (rangeOk) s_stats.xfDirtyPatches++;
            if (n < kXfSlotBytes)
                memset(dst + n, 0, (size_t)(kXfSlotBytes - n));
            s_stats.xfBytesUploaded += n;
            s_stats.uploadBytes += n;
        }
        s_stats.xfMemcpyNs += MonoNs() - tm0;
        s_xfBindOffset = off;
        s_xfRingPos = off + kXfSlotBytes;
        s_xfUploaded = true;
        s_xfLastOff = off;
        s_xfLastBytes = (uint32_t)n;
        s_xfLastGen = b.xfGeneration;
        s_stats.xfGenRecorded = s_xfLastGen;
        if (b.xfmem && n)
        {
            if (a5n)
            {
                // A5n dedup uses exact memcmp only (dirty-range reject + full confirm).
                // Skip post-copy hashing — fingerprinting is not consulted on the hot path.
                if (haveSourceHash)
                    s_xfLastHash = sourceHash; // retained for opt-off transitions / diagnostics
                else
                    s_xfLastHash = 0;
            }
            else
            {
                const uint64_t th1 = MonoNs();
                s_xfLastHash = Hash64Bytes(dst, n);
                s_stats.xfHashNs += MonoNs() - th1;
                s_stats.xfHashCalls++;
                s_stats.xfHashBytes += n;
            }
        }
        else
            s_xfLastHash = 0;
        s_stats.xfUploads++;
        if (s_xfRingPos > s_stats.xfRingHighWater) s_stats.xfRingHighWater = s_xfRingPos;
        const uint64_t slots = (uint64_t)(s_xfRingPos / kXfSlotBytes);
        if (slots > s_stats.xfPeakSlots) s_stats.xfPeakSlots = slots;
        return true;
    };
    // Mid-frame drain: GPU owns prior VB/IB/XF/desc ranges until the fence signals.
    // A5m geom-only path reclaims VB/IB after the wait but keeps XF/desc bump state
    // (same CB retired → those ranges are also idle; continuing the bump avoids re-upload).
    // A136: geom exhaustion uses non-blocking EarlySubmitRotate (next slot's arenas)
    // instead of waiting on the same slot — GPU overlaps remaining CPU decode/draw.
    auto flushFrame = [&](FrameSlot& fr, FlushReason reason) -> bool {
        if (!fr.recording) return true;
        if (EarlyDrawSubmitEnabled() && reason == FlushReason::Geom)
        {
            s_stats.flushGeom++;
            s_stats.flushGeomSoft++;
            if (!EarlySubmitRotate(error)) return false;
            ResetInlineCopyBudget();
            return true;
        }
        s_stats.midFrameFlushes++;
        if (reason == FlushReason::Geom) s_stats.flushGeom++;
        else if (reason == FlushReason::Xf) s_stats.flushXf++;
        else s_stats.flushDesc++;
        EndEfbPass(fr);
        CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
        fr.recording = false;
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &fr.cmd;
        LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
        MarkFrameSubmitted(fr);
        const uint64_t tw0 = MonoNs();
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
        s_stats.drawFlushWaitNs += MonoNs() - tw0;
        const bool geomSoft = GeomStreamOptEnabled() && reason == FlushReason::Geom;
        if (geomSoft)
        {
            // Geometry arenas wrap to 0; XF/desc still valid for new CB recording.
            InvalidateStickyDesc(); // new CB — drop bind sticky; sets remain until full reset
            fr.vbPos = 0;
            fr.ibPos = 0;
            ResetInlineCopyBudget();
            s_stats.flushGeomSoft++;
        }
        else
        {
            ResetFrameDescriptors(); // also InvalidateStickyDesc
            s_dynUboPos = 0;
            s_xfRingPos = 0;
            s_xfUploaded = false;
            s_xfLastHash = 0;
            s_xfLastOff = 0;
            s_xfLastBytes = 0;
            s_xfLastGen = 0;
            s_xfPrevBindOff = ~0ull;
            fr.vbPos = 0;
            fr.ibPos = 0;
            ResetInlineCopyBudget();
            if (reason == FlushReason::Geom) s_stats.flushGeomFull++;
        }
        return true;
    };

    FrameSlot* f = &s_frames[s_frameIdx];
    if (!EnsureFrameRecording(*f, error)) return false;

    VkDeviceSize vbOff = align(f->vbPos, vstride ? vstride : 16u);
    if (vbOff > f->vbPos) s_stats.geomVbPad += (vbOff - f->vbPos);
    if (vbOff + vbytes > f->vb.size || f->ibPos + ibytes > f->ib.size)
    {
        if (!flushFrame(*f, FlushReason::Geom)) return false;
        f = &s_frames[s_frameIdx];
        if (!EnsureFrameRecording(*f, error)) return false;
        vbOff = 0;
    }

    // A7p: prefer sealed resourceBindings.usedMaps; fall back to packet.usedMaps.
    const uint32_t mapMask =
        packet.resourceBindings.sealed ? packet.resourceBindings.usedMaps : packet.usedMaps;
    if (packet.resourceBindings.sealed)
    {
        s_a7pBindUse++;
        if (packet.resourceLayout && packet.resourceLayout->slotCount == 4 &&
            packet.resourceLayout->slots[3].kind == NativeResource::Kind::CombinedImageSampler &&
            packet.resourceLayout->slots[3].count == 8)
            s_a7pLayoutOk++;
    }
    if (!geomOnly)
    {
        const uint64_t tTex0 = MonoNs();
        const bool texOpt = VkTextureOptEnabled();
        for (int i = 0; i < 8; i++)
        {
            if (!(mapMask & (1u << i)))
            {
                texViews[i] = s_whiteTex.view;
                texSamps[i] = s_sampNearest;
                s_stickyTex[i] = {};
                continue;
            }
            const GfxTexBind& tb = packet.tex[i];
            // A121: EFB copies always re-resolve (snapshot view can change under same dest).
            // Regular textures sticky on key(+contentHash)+sampler within the recording CB.
            // A174: contentHash==0 still sticky on key+sampler (needed for A163 geom-only).
            if (texOpt && !tb.efbCopyAddr && s_stickyTex[i].valid && s_stickyTex[i].key == tb.key &&
                (tb.contentHash == 0 || s_stickyTex[i].contentHash == 0 ||
                 s_stickyTex[i].contentHash == tb.contentHash) &&
                StickySamplerMatches(s_stickyTex[i], tb, SamplerCacheKey(tb)))
            {
                texViews[i] = s_stickyTex[i].view;
                texSamps[i] = s_stickyTex[i].samp;
                s_stats.texStickyHit++;
                continue;
            }
            if (!UploadTex(tb, texViews[i], error)) return false;
            const uint64_t tS0 = MonoNs();
            texSamps[i] = GetOrCreateSampler(tb);
            s_stats.texSampNs += MonoNs() - tS0;
            s_stats.texStickyMiss++;
            if (texOpt && !tb.efbCopyAddr && texViews[i] != VK_NULL_HANDLE)
            {
                s_stickyTex[i].valid = true;
                s_stickyTex[i].key = tb.key;
                s_stickyTex[i].contentHash = tb.contentHash;
                s_stickyTex[i].sampKey = SamplerCacheKey(tb);
                s_stickyTex[i].minLod = tb.minLod;
                s_stickyTex[i].maxLod = tb.maxLod;
                s_stickyTex[i].view = texViews[i];
                s_stickyTex[i].samp = texSamps[i];
            }
            else
                s_stickyTex[i] = {};
        }
        s_stats.drawTexNs += MonoNs() - tTex0;
    }
    // UploadTex may have ended the EFB pass / switched recording state on same frame.
    f = &s_frames[s_frameIdx];
    if (!EnsureFrameRecording(*f, error)) return false;
    vbOff = align(f->vbPos, vstride ? vstride : 16u);
    if (vbOff > f->vbPos) s_stats.geomVbPad += (vbOff - f->vbPos);
    if (vbOff + vbytes > f->vb.size || f->ibPos + ibytes > f->ib.size)
    {
        if (!flushFrame(*f, FlushReason::Geom)) return false;
        f = &s_frames[s_frameIdx];
        if (!EnsureFrameRecording(*f, error)) return false;
        vbOff = 0;
    }

    const uint64_t tXf0 = MonoNs();
    s_stats.xfStateLookups++;
    // A164: skip forced re-upload when xfDirty but this generation is already on the GPU
    // ring. SealXf reuse clears dirty for the common Imm re-flush case; gen-match covers
    // dirty packets that still share s_xfLastGen (pointer rebound / partial seal).
    const bool xfGenHit = XfGenSkipEnabled() && s_xfUploaded && packet.xfDirty &&
                          packet.xfGeneration != 0 && packet.xfGeneration == s_xfLastGen;
    if (xfGenHit)
        s_stats.xfGenSkip++;
    else if (packet.xfDirty || !s_xfUploaded)
    {
        std::string xfErr;
        if (!uploadXfSlot(packet, xfErr))
        {
            if (!flushFrame(*f, FlushReason::Xf)) return false;
            f = &s_frames[s_frameIdx];
            if (!EnsureFrameRecording(*f, error)) return false;
            vbOff = 0;
            if (!uploadXfSlot(packet, error)) return false;
        }
    }
    else
        s_stats.xfCleanSkips++;
    s_stats.xfBindCount++;
    if (s_xfPrevBindOff == s_xfBindOffset)
        s_stats.xfBindReuse++;
    s_xfPrevBindOff = s_xfBindOffset;
    s_stats.drawXfNs += MonoNs() - tXf0;
    const uint64_t tDesc0 = MonoNs();
    VkDescriptorSet drawSet = VK_NULL_HANDLE;
    if (!AllocDrawDescriptors(packet, texViews, texSamps, drawSet, error))
    {
        if (!s_allocNeedFlush) return false;
        if (!flushFrame(*f, FlushReason::Desc)) return false;
        s_dynUboPos = 0;
        f = &s_frames[s_frameIdx];
        if (!EnsureFrameRecording(*f, error)) return false;
        vbOff = align(f->vbPos, vstride ? vstride : 16u);
        if (vbOff + vbytes > f->vb.size || f->ibPos + ibytes > f->ib.size)
        {
            error = "draw exceeds ring after flush";
            return false;
        }
        if (!uploadXfSlot(packet, error)) return false;
        if (!AllocDrawDescriptors(packet, texViews, texSamps, drawSet, error))
            return false;
    }
    s_stats.drawDescNs += MonoNs() - tDesc0;

    const uint64_t tCopy0 = MonoNs();
    {
        const uint64_t tv0 = MonoNs();
        CopyGeomBytes((uint8_t*)f->vb.mapped + vbOff, packet.verts, (size_t)vbytes);
        s_stats.geomVbCopyNs += MonoNs() - tv0;
        const uint64_t ti0 = MonoNs();
        CopyGeomBytes((uint8_t*)f->ib.mapped + f->ibPos, packet.indices, (size_t)ibytes);
        s_stats.geomIbCopyNs += MonoNs() - ti0;
        if (vbytes < 256) s_stats.geomCopySmall++;
        else s_stats.geomCopyLarge++;
        if (ibytes < 256) s_stats.geomCopySmall++;
        else s_stats.geomCopyLarge++;
        if (vbytes > s_stats.geomMaxCopy) s_stats.geomMaxCopy = vbytes;
        if (ibytes > s_stats.geomMaxCopy) s_stats.geomMaxCopy = ibytes;
    }
    const VkDeviceSize ibOff = f->ibPos;
    f->vbPos = vbOff + vbytes;
    f->ibPos = ibOff + ibytes;
    s_stats.uploadBytes += vbytes + ibytes;
    s_stats.geomVbBytes += vbytes;
    s_stats.geomIbBytes += ibytes;
    s_stats.geomVbCopies++;
    s_stats.geomIbCopies++;
    if (f->vbPos > s_stats.geomVbPeak) s_stats.geomVbPeak = f->vbPos;
    if (f->ibPos > s_stats.geomIbPeak) s_stats.geomIbPeak = f->ibPos;
    s_stats.drawCopyNs += MonoNs() - tCopy0;

    if (!BeginEfbPass(*f, false, nullptr, 1.0f)) return false;

    if (!geomOnly)
    {
        const uint64_t tPipe0 = MonoNs();
        const uint64_t tPk0 = MonoNs();
        // A7k: use sealed NativePipeline from packet; align module-cache hashes from this draw.
        PipeKey pk = *packet.pipeline;
        if (pk.vsKeyHash != vsHash || pk.psKeyHash != psHash)
        {
            pk.vsKeyHash = vsHash;
            pk.psKeyHash = psHash;
            pk = *NativePipeline::Intern(pk);
        }
        s_stats.pipeKeyNs += MonoNs() - tPk0;
        const bool a5oPipe = a5oSh; // same switch: sticky pipe rides with shader-pipe opt
        bool pipeResolved = false;
        if (a5oPipe && s_stickyPipeValid && pk == s_stickyPipeKey)
        {
            pipe = s_stickyPipeObj;
            s_stats.pipeStickyHit++;
            s_stats.pipelineHits++;
            pipeResolved = true;
        }
        else if (a5pLook && FindLastPipe(pk, pipe))
        {
            s_stats.pipeLastHit++;
            s_stats.pipelineHits++;
            pipeResolved = true;
            if (a5oPipe) s_stats.pipeStickyMiss++;
        }
        else
        {
            if (a5oPipe) s_stats.pipeStickyMiss++;
            if (a5pLook) s_stats.pipeLastMiss++;
            pipe = GetOrCreatePipe(pk, error);
            pipeResolved = pipe != VK_NULL_HANDLE;
        }
        if (a5oPipe && pipe)
        {
            s_stickyPipeKey = pk;
            s_stickyPipeObj = pipe;
            s_stickyPipeValid = true;
        }
        if (a5pLook && pipe) RememberLastPipe(pk, pipe);
        (void)pipeResolved;
        s_stats.drawPipeNs += MonoNs() - tPipe0;
    }
    else
    {
        s_stats.pipeStickyHit++;
        s_stats.pipelineHits++;
    }
    if (!pipe) return false;

    const uint64_t tRec0 = MonoNs();
    const bool a5lBind = A5lBindSkipEnabled();
    if (!a5lBind || pipe != s_boundPipe)
    {
        pfn_vkCmdBindPipeline(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        s_boundPipe = pipe;
    }
    else
        s_stats.bindPipeSkip++;
    const VkIndexType vkIndexType = (draw.indexType == NativeDraw::IndexType::U16)
                                        ? VK_INDEX_TYPE_UINT16
                                        : VK_INDEX_TYPE_UINT32;
    const uint32_t idxStride = (vkIndexType == VK_INDEX_TYPE_UINT16) ? 2u : 4u;
    uint32_t drawFirstIndex = draw.firstIndex;
    int32_t drawBaseVertex = draw.baseVertex;
    const bool a132 = GeomBaseBindEnabled();
    bool usedBaseBind = false;
    if (a132 && vstride > 0 && (vbOff % vstride) == 0 && (ibOff % idxStride) == 0)
    {
        const uint64_t vertOffU = vbOff / vstride;
        if (vertOffU <= (uint64_t)INT32_MAX)
        {
            const VkDeviceSize zero = 0;
            if (!s_geomBaseBound || s_boundVbBuf != f->vb.buf)
            {
                pfn_vkCmdBindVertexBuffers(f->cmd, 0, 1, &f->vb.buf, &zero);
                s_boundVbBuf = f->vb.buf;
                s_stats.bindVbBase++;
            }
            else
                s_stats.bindVbSkip++;
            if (!s_geomBaseBound || s_boundIbBuf != f->ib.buf || s_boundIbType != vkIndexType)
            {
                pfn_vkCmdBindIndexBuffer(f->cmd, f->ib.buf, 0, vkIndexType);
                s_boundIbBuf = f->ib.buf;
                s_boundIbType = vkIndexType;
                s_stats.bindIbBase++;
            }
            else
                s_stats.bindIbSkip++;
            s_geomBaseBound = true;
            drawFirstIndex = (uint32_t)(ibOff / idxStride) + draw.firstIndex;
            drawBaseVertex = (int32_t)vertOffU + draw.baseVertex;
            usedBaseBind = true;
        }
    }
    if (!usedBaseBind)
    {
        if (a132) s_stats.geomBaseBindFallback++;
        VkDeviceSize off = vbOff;
        pfn_vkCmdBindVertexBuffers(f->cmd, 0, 1, &f->vb.buf, &off);
        pfn_vkCmdBindIndexBuffer(f->cmd, f->ib.buf, ibOff, vkIndexType);
        // Offset binds desync base sticky for the rest of the CB.
        s_boundVbBuf = VK_NULL_HANDLE;
        s_boundIbBuf = VK_NULL_HANDLE;
        s_geomBaseBound = false;
    }
    {
        const uint32_t dynN = XfDynamicSsboEnabled() ? 3u : 2u;
        // A175: sticky desc often returns the same set + dyn offs under A164 xfGenSkip —
        // skip the bind cmd when unchanged within the recording CB.
        bool sameDesc = a5lBind && s_boundDescSet == drawSet && s_boundDynN == dynN;
        if (sameDesc)
        {
            for (uint32_t i = 0; i < dynN; i++)
            {
                if (s_boundDynOffs[i] != s_lastDynOffs[i])
                {
                    sameDesc = false;
                    break;
                }
            }
        }
        if (!sameDesc)
        {
            pfn_vkCmdBindDescriptorSets(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_pipeLayout, 0, 1,
                                        &drawSet, dynN, s_lastDynOffs);
            s_boundDescSet = drawSet;
            s_boundDynN = dynN;
            for (uint32_t i = 0; i < dynN; i++)
                s_boundDynOffs[i] = s_lastDynOffs[i];
        }
        else
            s_stats.bindDescSkip++;
    }

    VkViewport vp{};
    vp.x = packet.viewport.x;
    vp.y = packet.viewport.y;
    vp.width = std::max(1.0f, packet.viewport.w);
    vp.height = std::max(1.0f, packet.viewport.h);
    s_a147VpX = vp.x;
    s_a147VpY = vp.y;
    s_a147VpW = vp.width;
    s_a147VpH = vp.height;
    if (vp.x + vp.width > s_a147MaxRight) s_a147MaxRight = vp.x + vp.width;
    if (vp.y + vp.height > s_a147MaxBottom) s_a147MaxBottom = vp.y + vp.height;
    if (vp.x < 0.f || vp.y < 0.f || vp.x + vp.width > (float)s_efbW || vp.y + vp.height > (float)s_efbH)
    {
        if (s_a147VpOver < 8)
            LOG_WARN("A147 viewport outside EFB {}x{} vp=({:.1f},{:.1f},{:.1f},{:.1f})", s_efbW, s_efbH, vp.x, vp.y,
                     vp.width, vp.height);
        s_a147VpOver++;
    }
    vp.minDepth = packet.viewport.minDepth;
    vp.maxDepth = packet.viewport.maxDepth;
    if (!a5lBind || !s_haveBoundVp || std::memcmp(&vp, &s_boundVp, sizeof(vp)) != 0)
    {
        pfn_vkCmdSetViewport(f->cmd, 0, 1, &vp);
        s_boundVp = vp;
        s_haveBoundVp = true;
    }
    else
        s_stats.bindVpSkip++;
    VkRect2D sc{};
    sc.offset = { packet.scissor.x, packet.scissor.y };
    sc.extent = { (uint32_t)std::max(1, packet.scissor.w), (uint32_t)std::max(1, packet.scissor.h) };
    s_a147ScX = sc.offset.x;
    s_a147ScY = sc.offset.y;
    s_a147ScW = (int)sc.extent.width;
    s_a147ScH = (int)sc.extent.height;
    if (sc.offset.x < 0 || sc.offset.y < 0 ||
        sc.offset.x + (int)sc.extent.width > (int)s_efbW ||
        sc.offset.y + (int)sc.extent.height > (int)s_efbH)
        s_a147ScOver++;
    if (!a5lBind || !s_haveBoundSc || std::memcmp(&sc, &s_boundSc, sizeof(sc)) != 0)
    {
        pfn_vkCmdSetScissor(f->cmd, 0, 1, &sc);
        s_boundSc = sc;
        s_haveBoundSc = true;
    }
    else
        s_stats.bindScissorSkip++;

    pfn_vkCmdDrawIndexed(f->cmd, draw.indexCount, draw.instanceCount, drawFirstIndex, drawBaseVertex,
                         draw.firstInstance);
    s_stats.drawRecordNsEx += MonoNs() - tRec0;
    s_stats.draws++;
    s_drawsInCb++;
    s_stats.vertices += draw.vertexCount;
    s_stats.indices += draw.indexCount;
    s_stats.drawEntryNs += MonoNs() - tDraw0;
    s_stats.drawRecordNs += MonoNs() - tDraw0; // legacy alias
    // A5q: snapshot bind identity for DRAW_DUMP (cheap; always updated).
    {
        auto fnv = [](const void* p, size_t n) {
            uint64_t h = 0xcbf29ce484222325ull;
            const auto* b = static_cast<const uint8_t*>(p);
            for (size_t i = 0; i < n; i++)
            {
                h ^= b[i];
                h *= 0x100000001b3ull;
            }
            return h;
        };
        s_lastDraw.drawId = s_stats.draws;
        s_lastDraw.frameSlot = s_frameIdx;
        s_lastDraw.xfBindOffset = (uint64_t)s_xfBindOffset;
        s_lastDraw.xfSlotBytes = (uint64_t)kXfSlotBytes;
        s_lastDraw.xfGeneration = s_xfLastGen;
        s_lastDraw.xfBufHandle = (uint64_t)(uintptr_t)s_xfBuf.buf;
        s_lastDraw.descSetHandle = (uint64_t)(uintptr_t)drawSet;
        s_lastDraw.pipelineHandle = (uint64_t)(uintptr_t)pipe;
        s_lastDraw.fenceHandle = (uint64_t)(uintptr_t)f->fence;
        s_lastDraw.fenceSubmitted = s_frameFenceSubmitted[s_frameIdx];
        s_lastDraw.vsKeyHash =
            packet.shader ? NativeShader::Hash(packet.shader->vs)
                          : (packet.hasShaderKeys ? fnv(&packet.vsKey, sizeof(packet.vsKey)) : 0);
        s_lastDraw.psKeyHash =
            packet.shader ? NativeShader::Hash(packet.shader->ps)
                          : (packet.hasShaderKeys ? fnv(&packet.psKey, sizeof(packet.psKey)) : 0);
    }
    // A163: warm next draw's geom-only eligibility (cleared with sticky on new CB).
    s_a163LastShader = packet.shader;
    s_a163LastPipeline = packet.pipeline;
    // A136: kick GPU while GX continues nestDecode / further draws (A124 Present still
    // waits the final draw fence before Acquire/SubmitPresent).
    if (EarlyDrawSubmitEnabled() && s_drawsInCb >= s_a136EarlyChunk)
    {
        if (!EarlySubmitRotate(error)) return false;
    }
    return true;
}


static bool A147GpuFaultFixEnabled();
static void ClampToEfb(int32_t& x0, int32_t& y0, int32_t& x1, int32_t& y1);

bool VkGx_ClearEfb(int x0, int y0, int x1, int y1, float r, float g, float b, float a, float depth,
                   bool clearColor, bool clearDepth, std::string& error)
{
    std::lock_guard lk(s_mu);
    if (!s_active) return true;
    FrameSlot& fr = s_frames[s_frameIdx];
    if (!EnsureFrameRecording(fr, error)) return false;
    if (!BeginEfbPass(fr, false, nullptr, 1.0f)) return false;

    VkClearAttachment atts[2]{};
    uint32_t n = 0;
    if (clearColor)
    {
        atts[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        atts[n].colorAttachment = 0;
        atts[n].clearValue.color.float32[0] = r;
        atts[n].clearValue.color.float32[1] = g;
        atts[n].clearValue.color.float32[2] = b;
        atts[n].clearValue.color.float32[3] = a;
        n++;
    }
    if (clearDepth)
    {
        atts[n].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        atts[n].clearValue.depthStencil.depth = depth;
        n++;
    }
    if (!n) return true;
    int32_t cx0 = x0 * s_scale, cy0 = y0 * s_scale, cx1 = x1 * s_scale, cy1 = y1 * s_scale;
    if (A147GpuFaultFixEnabled())
        ClampToEfb(cx0, cy0, cx1, cy1);
    if (cx1 <= cx0 || cy1 <= cy0) return true;
    VkClearRect rect{};
    rect.rect.offset = { cx0, cy0 };
    rect.rect.extent = { (uint32_t)(cx1 - cx0), (uint32_t)(cy1 - cy0) };
    rect.layerCount = 1;
    pfn_vkCmdClearAttachments(fr.cmd, n, atts, 1, &rect);
    return true;
}

// A7y: read back the final swapchain image (RGBA) after present fence — correlate with
// compositor captures. SCR_A7Y_SWAP_DUMP=<dir> writes swap_XXXX.png + swap_XXXX.txt.
static void A7yDumpFinalSwapchain(uint32_t imageIndex, uint32_t w, uint32_t h, int sx, int sy, int sw, int sh,
                                  const PresentLetterbox& lb)
{
    static int s_dumpEvery = -2; // -2 uninit, -1 off, >0 period
    static int s_dumpLeft = 0;
    static std::string s_dumpDir;
    if (s_dumpEvery == -2)
    {
        const char* d = std::getenv("SCR_A7Y_SWAP_DUMP");
        if (!d || !d[0])
        {
            s_dumpEvery = -1;
        }
        else
        {
            s_dumpDir = d;
            const char* n = std::getenv("SCR_A7Y_SWAP_DUMP_COUNT");
            s_dumpLeft = (n && n[0]) ? std::max(1, atoi(n)) : 8;
            const char* e = std::getenv("SCR_A7Y_SWAP_DUMP_EVERY");
            s_dumpEvery = (e && e[0]) ? std::max(1, atoi(e)) : 30;
            std::error_code ec;
            std::filesystem::create_directories(s_dumpDir, ec);
            LOG_INFO("A7y: swapchain RGBA dump → {} every {} frames, count={}", s_dumpDir, s_dumpEvery, s_dumpLeft);
        }
    }
    if (s_dumpEvery < 0 || s_dumpLeft <= 0 || !Vk_SwapchainSupportsTransferSrc()) return;
    if ((s_stats.presentCount % (uint64_t)s_dumpEvery) != 0) return;

    VkDevice dev = Vk_GetDevice();
    VkImage img = Vk_GetSwapchainImage(imageIndex);
    if (!dev || !img || w < 1 || h < 1) return;

    const VkDeviceSize rowPitch = (VkDeviceSize)w * 4u;
    const VkDeviceSize size = rowPitch * h;
    Buf staging{};
    if (!CreateBuf(staging, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
        return;

    VkCommandBuffer cmd = s_presentCmd;
    pfn_vkResetCommandBuffer(cmd, 0);
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (pfn_vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS)
    {
        DestroyBuf(staging);
        return;
    }
    Barrier(cmd, img, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
            VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.bufferRowLength = w;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent = { w, h, 1 };
    pfn_vkCmdCopyImageToBuffer(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.buf, 1, &region);
    Barrier(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, 0);
    pfn_vkEndCommandBuffer(cmd);

    VkFence fence = s_frames[s_frameIdx].fence;
    pfn_vkResetFences(dev, 1, &fence);
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fence) != VK_SUCCESS)
    {
        DestroyBuf(staging);
        return;
    }
    pfn_vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);

    const auto* px = (const uint8_t*)staging.mapped;
    auto sample = [&](uint32_t x, uint32_t y) {
        x = std::min(x, w - 1);
        y = std::min(y, h - 1);
        const uint8_t* p = px + ((size_t)y * w + x) * 4u;
        // B8G8R8A8_UNORM in memory: B,G,R,A
        return std::array<int, 4>{ p[2], p[1], p[0], p[3] };
    };
    double sumRgb = 0, sumA = 0, sumTl = 0, sumRest = 0;
    uint64_t zeroA = 0, n = (uint64_t)w * h, nTl = 0, nRest = 0;
    for (uint32_t y = 0; y < h; y++)
    {
        for (uint32_t x = 0; x < w; x++)
        {
            const uint8_t* p = px + ((size_t)y * w + x) * 4u;
            const double lum = (p[0] + p[1] + p[2]) / 3.0;
            sumRgb += lum;
            sumA += p[3];
            if (p[3] == 0) zeroA++;
            if (x < 640 && y < 480)
            {
                sumTl += lum;
                nTl++;
            }
            else
            {
                sumRest += lum;
                nRest++;
            }
        }
    }
    const uint64_t serial = Vk_PresentSerial();
    const std::string base = s_dumpDir + "/swap_" + std::to_string(serial);
    {
        // 24-bit BMP (BGR top-down).
        const int rowBytes = ((int)w * 3 + 3) & ~3;
        std::vector<uint8_t> bmp(54 + (size_t)rowBytes * h);
        bmp[0] = 'B';
        bmp[1] = 'M';
        const uint32_t fileSize = (uint32_t)bmp.size();
        memcpy(bmp.data() + 2, &fileSize, 4);
        const uint32_t offBits = 54, dib = 40;
        memcpy(bmp.data() + 10, &offBits, 4);
        memcpy(bmp.data() + 14, &dib, 4);
        memcpy(bmp.data() + 18, &w, 4);
        const int32_t hm = -(int32_t)h;
        memcpy(bmp.data() + 22, &hm, 4);
        const uint16_t planes = 1, bpp = 24;
        memcpy(bmp.data() + 26, &planes, 2);
        memcpy(bmp.data() + 28, &bpp, 2);
        for (uint32_t y = 0; y < h; y++)
        {
            const uint8_t* src = px + (size_t)y * w * 4u;
            uint8_t* dst = bmp.data() + 54 + (size_t)y * rowBytes;
            for (uint32_t x = 0; x < w; x++)
            {
                dst[x * 3 + 0] = src[x * 4 + 0];
                dst[x * 3 + 1] = src[x * 4 + 1];
                dst[x * 3 + 2] = src[x * 4 + 2];
            }
        }
        if (FILE* f = fopen((base + ".bmp").c_str(), "wb"))
        {
            fwrite(bmp.data(), 1, bmp.size(), f);
            fclose(f);
        }
    }
    const auto c0 = sample(0, 0);
    const auto cC = sample(w / 2, h / 2);
    const auto cTl = sample(320, 240);
    const auto cBr = sample(w - 1, h - 1);
    if (FILE* f = fopen((base + ".txt").c_str(), "w"))
    {
        fprintf(f,
                "serial=%llu image=%u extent=%ux%u format=%d colorSpace=%d compositeAlpha=0x%x gen=%llu\n"
                "xfb=%dx%d@%d,%d letterbox=(%.0f,%.0f)%.0fx%.0f\n"
                "meanRGB=%.2f meanA=%.2f zeroA=%llu/%llu tl640x480=%.2f rest=%.2f\n"
                "px(0,0)=R%d G%d B%d A%d\n"
                "px(center)=R%d G%d B%d A%d\n"
                "px(320,240)=R%d G%d B%d A%d\n"
                "px(br)=R%d G%d B%d A%d\n",
                (unsigned long long)serial, imageIndex, w, h, (int)Vk_GetSwapchainFormat(),
                (int)Vk_SwapchainColorSpace(), (unsigned)Vk_SwapchainCompositeAlpha(),
                (unsigned long long)Vk_SwapchainGeneration(), sw, sh, sx, sy, lb.x, lb.y, lb.w, lb.h,
                sumRgb / (double)n, sumA / (double)n, (unsigned long long)zeroA, (unsigned long long)n,
                nTl ? sumTl / (double)nTl : 0.0, nRest ? sumRest / (double)nRest : 0.0, c0[0], c0[1], c0[2],
                c0[3], cC[0], cC[1], cC[2], cC[3], cTl[0], cTl[1], cTl[2], cTl[3], cBr[0], cBr[1], cBr[2],
                cBr[3]);
        fclose(f);
    }
    LOG_INFO("A7y swap-dump serial={} {}x{} meanRGB={:.1f} meanA={:.1f} zeroA={}/{} tl={:.1f} rest={:.1f} "
             "center=R{}G{}B{}A{} composite=0x{:x} → {}",
             serial, w, h, sumRgb / (double)n, sumA / (double)n, zeroA, n, nTl ? sumTl / (double)nTl : 0.0,
             nRest ? sumRest / (double)nRest : 0.0, cC[0], cC[1], cC[2], cC[3],
             (unsigned)Vk_SwapchainCompositeAlpha(), base);
    DestroyBuf(staging);
    s_dumpLeft--;
}

bool VkGx_PresentXfb(int sx, int sy, int sw, int sh, std::string& error)
{
    // Hold s_mu for the entire present. The GX draw path runs on a separate thread
    // ("GX: running on a separate thread"); unlocking around acquire/submit let Draw
    // mutate the same command buffer / frame slot concurrently → RADV DEVICE_LOST.
    std::lock_guard lk(s_mu);
    // A200: end Present timing before autosave/prof logs so status present ms matches
    // D3D11 Video_Present (work only) — not LOG_INFO / NandAutosave tails.
    struct PresentPerfGuard
    {
        bool active = true;
        ~PresentPerfGuard()
        {
            if (active) Perf_OnPresentEnd();
        }
        void End()
        {
            if (!active) return;
            Perf_OnPresentEnd();
            active = false;
        }
    } presentPerfGuard;
    Perf_OnPresentBegin();
    const uint64_t tPresentWall0 = MonoNs();
    static uint64_t s_drawsAtLastPresent = 0;
    if (!s_active) return true;
    if (s_deviceLost)
    {
        error = "vulkan device previously lost";
        return false;
    }
    if (!Vk_SwapchainSupportsTransferDst())
    {
        error = "swapchain lacks TRANSFER_DST (cannot blit XFB); see A4d docs";
        return false;
    }
    if (!s_presentCmd)
    {
        error = "present command buffer missing";
        return false;
    }

    FrameSlot& fr = s_frames[s_frameIdx];
    static int s_presentChain = -1;
    static int s_a4mProf = -1;
    static int s_chainDiag = -1;
    static int s_a135Defer = -1;
    static const char* s_chainStage = "idle";
    if (s_presentChain < 0)
    {
        // A124: safe present chain default ON — signal sem + record present while GPU runs
        // draw, then CPU-wait the draw fence before Acquire/SubmitPresent (A4n fence-join).
        // SCR_A124_PRESENT_CHAIN=0 restores wait-before-record. Full async remains
        // SCR_A4N_PRESENT_ASYNC=1 only (still hang-prone outdoors).
        const char* e124 = std::getenv("SCR_A124_PRESENT_CHAIN");
        const bool a124 = !(e124 && e124[0] == '0');
        s_presentChain =
            (a124 || EnvFlag("SCR_A4M_PRESENT_CHAIN") || EnvFlag("SCR_A4N_PRESENT_ASYNC")) ? 1 : 0;
        if (EnvFlag("SCR_A4N_PRESENT_ASYNC"))
            LOG_INFO("A4n: PRESENT_ASYNC=1 — full draw→present sem chain (experimental)");
        else if (s_presentChain)
            LOG_INFO("A124: PRESENT_CHAIN=1 (default) — record-overlap + draw-fence before present "
                     "submit (set SCR_A124_PRESENT_CHAIN=0 to disable)");
        else
            LOG_INFO("A124: present chain off (SCR_A124_PRESENT_CHAIN=0)");
    }
    if (s_a135Defer < 0)
    {
        // A135: defer WaitLastSubmit to the next Present entry so GX decode/draw can
        // overlap GPU present. Same-queue submit order keeps EFB/present lifetime safe;
        // entry wait still gates presentCmd reset. Opt-out SCR_A135_PRESENT_WAIT_DEFER=0.
        const char* e135 = std::getenv("SCR_A135_PRESENT_WAIT_DEFER");
        s_a135Defer = !(e135 && e135[0] == '0') ? 1 : 0;
        if (s_a135Defer)
            LOG_INFO("A135: PRESENT_WAIT_DEFER=1 (default) — WaitLastSubmit at next Present entry "
                     "(set SCR_A135_PRESENT_WAIT_DEFER=0 to restore end-of-present wait)");
        else
            LOG_INFO("A135: PRESENT_WAIT_DEFER=0 — WaitLastSubmit at Present end");
    }
    if (s_a4mProf < 0) s_a4mProf = EnvFlag("SCR_A4M_PROF") || EnvFlag("SCR_A4N_PROF");
    if (s_chainDiag < 0) s_chainDiag = EnvFlag("SCR_A4N_CHAIN_DIAG");
    static int s_asyncChain = -1;
    if (s_asyncChain < 0)
    {
        // A200: DX11 Video_Present shape — GPU-side draw→present join (no CPU
        // WaitForFences). Cuts heavy present ~5.6 ms → ~0.12 ms (D3D11 ~0.07 ms).
        // SCR_A4N_PRESENT_ASYNC=1 forces on; SCR_A200_DX11_PRESENT=0 restores A124
        // safe-chain CPU fence join (unique unchanged; present status regresses).
        const char* e200 = std::getenv("SCR_A200_DX11_PRESENT");
        const bool a200 = !(e200 && e200[0] == '0');
        s_asyncChain = (EnvFlag("SCR_A4N_PRESENT_ASYNC") || a200) ? 1 : 0;
        if (EnvFlag("SCR_A4N_PRESENT_ASYNC"))
            LOG_INFO("A4n: PRESENT_ASYNC=1 — full draw→present sem chain");
        else if (s_asyncChain)
            LOG_INFO("A200: DX11_PRESENT=1 (default) — GPU sem join, no CPU draw-fence wait "
                     "(set SCR_A200_DX11_PRESENT=0 for A124 safe-chain CPU wait)");
    }
    const bool asyncChain = s_asyncChain != 0;
    auto setStage = [&](const char* st) {
        s_chainStage = st;
        if (s_chainDiag) LOG_INFO("A4n-chain: stage={} serial={} pendingSem={}", st, Vk_PresentSerial(),
                                  s_efbReadySemPending ? 1 : 0);
    };
    setStage("present_enter");

    // A135: retire previous present CB before ResetCommandBuffer (required for reuse).
    // Between XFBs the GX thread usually spends tens of ms in decode — fence is ready.
    if (s_presentCbInFlight)
    {
        setStage("entry_wait_last_submit");
        Vk_WaitLastSubmit();
        const uint64_t entryNs = Vk_LastPresentWaitNs();
        s_stats.presentEntryWaitNs += entryNs;
        s_stats.presentWaitNs += entryNs;
        if (Vk_LastPresentAlreadySignaled()) s_stats.presentFenceReady++;
        ResolveGpuTimestamps();
        s_presentCbInFlight = false;
    }

    // Consume a signaled efb-ready semaphore if present submit will not wait on it
    // (Acquire/Begin failure after draw flush). Binary semaphores must be waited once.
    auto consumeEfbReadySem = [&]() {
        if (!s_efbReadySemPending || !s_efbReadySem) return;
        setStage("consume_sem_wait_draw");
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
        VkPipelineStageFlags st = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
        VkSubmitInfo drain{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        drain.waitSemaphoreCount = 1;
        drain.pWaitSemaphores = &s_efbReadySem;
        drain.pWaitDstStageMask = &st;
        auto qsubmit = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit");
        pfn_vkResetFences(Vk_GetDevice(), 1, &fr.fence);
        setStage("consume_sem_submit");
        qsubmit(Vk_GetGraphicsQueue(), 1, &drain, fr.fence);
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
        s_efbReadySemPending = false;
        setStage("consume_sem_done");
    };

    bool drawSignaledSem = false;
    // Finish any in-progress GX draws before present (separate submit).
    // A200: time EndEfbPass+QueueSubmit separately from fence wait — this kick is the
    // remaining Present CPU vs D3D11 Video_Present (~0.05 ms) when async skips the wait.
    if (fr.recording)
    {
        const uint64_t tk0 = MonoNs();
        setStage("draw_flush_end_cb");
        EndEfbPass(fr);
        CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
        fr.recording = false;
        // A81: drop A5l sticky before the next EnsureFrameRecording opens a new CB.
        InvalidateStickyDesc();
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &fr.cmd;
        if (s_presentChain && s_efbReadySem && !s_efbReadySemPending)
        {
            si.signalSemaphoreCount = 1;
            si.pSignalSemaphores = &s_efbReadySem;
            drawSignaledSem = true;
        }
        auto qsubmit = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit");
        setStage("draw_flush_submit");
        Vk_NoteSubmit("draw-flush", s_frameIdx, s_drawsInCb);
        VkResult sr = qsubmit(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
        s_stats.presentDrawKickNs += MonoNs() - tk0;
        s_stats.presentDrawKickCount++;
        if (sr != VK_SUCCESS)
        {
            if (sr == VK_ERROR_DEVICE_LOST)
            {
                s_deviceLost = true;
                Vk_NoteDeviceLost(sr, "vkQueueSubmit draw flush");
            }
            error = "vkQueueSubmit (draw flush) failed (" + std::to_string((int)sr) + ") serial=" +
                    std::to_string(Vk_PresentSerial());
            return false;
        }
        MarkFrameSubmitted(fr);
        s_drawsInCb = 0;
        if (drawSignaledSem)
            s_efbReadySemPending = true;
        else
        {
            // No chain: wait draw before touching present CB / EFB layout assumptions.
            const uint64_t tw0 = MonoNs();
            setStage("draw_flush_wait");
            pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
            s_stats.presentDrawFlushNs += MonoNs() - tw0;
        }
    }

    // A80: after draw flush, classify before touching the swapchain. Clear-only after
    // content holds the previous swapchain image so a stall cannot freeze a freshly
    // cleared black frame. Fades that still draw classify as content and present normally.
    {
        const uint64_t drawsNow = s_stats.draws;
        const uint32_t delta =
            drawsNow >= s_drawsAtLastPresent ? (uint32_t)(drawsNow - s_drawsAtLastPresent) : 0u;
        extern uint32_t g_framesPresented;
        A80_OnXfbPresented((uint64_t)g_framesPresented + 1ull, delta);
        if (A80_ShouldHoldLastGood())
        {
            s_drawsAtLastPresent = drawsNow;
            Perf_NoteXfbDraws(delta);
            s_stats.presentCount++;
            s_stats.presentWallNs += MonoNs() - tPresentWall0;
            presentPerfGuard.End();
            LOG_INFO("A80: hold last-good present (skip swapchain update) xfb≈{} draws={}",
                     g_framesPresented + 1u, delta);
            // Consume efb-ready sem if the draw flush signaled it — present submit skipped.
            consumeEfbReadySem();
            return true;
        }
        s_drawsAtLastPresent = drawsNow;
        Perf_NoteXfbDraws(delta);
    }

    // Present uses a dedicated CB so draw-frame recording state stays untouched.
    // With safe chain: record while GPU executes draw (CPU/GPU overlap).
    setStage("present_record");
    pfn_vkResetCommandBuffer(s_presentCmd, 0);
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (pfn_vkBeginCommandBuffer(s_presentCmd, &bi) != VK_SUCCESS)
    {
        consumeEfbReadySem();
        error = "present BeginCommandBuffer failed";
        return false;
    }

    Barrier(s_presentCmd, s_efbColor.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);

    // A4n safe chain: after recording, wait draw fence before Acquire/Submit (unless ASYNC).
    // Root cause of A4m outdoor hang: SubmitPresent waited on efbReady concurrently with
    // Acquire/inFlight reuse while the draw CB was still heavy — liveness not guaranteed
    // under load without a CPU draw completion before queueing present. Safe chain keeps
    // record-overlap but joins on the draw fence here; ASYNC retains the old behaviour.
    if (drawSignaledSem && !asyncChain)
    {
        const uint64_t tw0 = MonoNs();
        setStage("safe_chain_wait_draw");
        VkResult wr = VK_SUCCESS;
        // A135: skip WaitForFences when draw already finished during present-record overlap.
        if (pfn_vkGetFenceStatus &&
            pfn_vkGetFenceStatus(Vk_GetDevice(), fr.fence) == VK_SUCCESS)
        {
            s_stats.presentFenceReady++;
            wr = VK_SUCCESS;
        }
        else
        {
            wr = pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE,
                                    8ull * 1000ull * 1000ull * 1000ull);
        }
        s_stats.presentDrawFlushNs += MonoNs() - tw0;
        if (wr == VK_TIMEOUT)
        {
            LOG_ERROR("A4n: draw fence TIMEOUT before present (stage={} pendingSem={})", s_chainStage,
                      s_efbReadySemPending ? 1 : 0);
            consumeEfbReadySem();
            error = "present draw-fence timeout";
            s_deviceLost = true;
            return false;
        }
    }

    uint32_t imageIndex = 0;
    std::string acqErr;
    setStage("acquire");
    const uint64_t tacq0 = MonoNs();
    if (!Vk_AcquireImage(imageIndex, acqErr))
    {
        s_stats.presentAcquireNs += MonoNs() - tacq0;
        pfn_vkEndCommandBuffer(s_presentCmd);
        consumeEfbReadySem();
        error = acqErr;
        if (acqErr.find("(-4)") != std::string::npos) s_deviceLost = true;
        return false;
    }
    s_stats.presentAcquireNs += MonoNs() - tacq0;

    const uint64_t trec0 = MonoNs();
    VkImage swapImg = Vk_GetSwapchainImage(imageIndex);
    VkExtent2D ext = Vk_GetSwapchainExtent();
    Barrier(s_presentCmd, swapImg, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT);

    VkImageBlit blit{};
    blit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.srcSubresource.layerCount = 1;
    blit.srcOffsets[0] = { sx * s_scale, sy * s_scale, 0 };
    blit.srcOffsets[1] = { (sx + sw) * s_scale, (sy + sh) * s_scale, 1 };
    blit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    blit.dstSubresource.layerCount = 1;
    // A6f: launcher widescreen + integer_scale (same math as D3D11 Video_Present).
    extern VideoConfig g_videoConfig;
    const PresentLetterbox lb = Present_ComputeLetterbox((float)ext.width, (float)ext.height,
                                                         g_videoConfig.widescreen, g_videoConfig.integerScale);
    int32_t dx0 = (int32_t)lb.x, dy0 = (int32_t)lb.y;
    int32_t dx1 = (int32_t)(lb.x + lb.w), dy1 = (int32_t)(lb.y + lb.h);
    if (dx1 <= dx0) dx1 = dx0 + 1;
    if (dy1 <= dy0) dy1 = dy0 + 1;
    // A7w/A7x: present geometry + optional recurring window audit.
    {
        static bool s_loggedPresentGeom = false;
        static int s_auditEvery = -1;
        if (s_auditEvery < 0)
        {
            const char* e = std::getenv("SCR_A7X_WINDOW_AUDIT");
            s_auditEvery = (e && e[0] && e[0] != '0') ? std::max(1, atoi(e)) : 0;
        }
        if (!s_loggedPresentGeom || (s_auditEvery > 0 && (s_stats.presentCount % (uint64_t)s_auditEvery) == 0))
        {
            int cw = 0, ch = 0;
            Window_ClientSize(cw, ch);
            LOG_INFO("vulkan present: window={}x{} swapchain={}x{} xfb={}x{}@{},{} letterbox=({},{}){}x{} "
                     "widescreen={} integerScale={} serial={}",
                     cw, ch, ext.width, ext.height, sw, sh, sx, sy, dx0, dy0, dx1 - dx0, dy1 - dy0,
                     g_videoConfig.widescreen ? 1 : 0, g_videoConfig.integerScale ? 1 : 0, Vk_PresentSerial());
            if (!s_loggedPresentGeom || s_auditEvery > 0)
                Window_AuditLog(s_loggedPresentGeom ? "present_periodic" : "present_first");
            s_loggedPresentGeom = true;
        }
    }
    blit.dstOffsets[0] = { dx0, dy0, 0 };
    blit.dstOffsets[1] = { dx1, dy1, 1 };
    // Clear letterbox bars (blit alone leaves stale edge pixels). A7x: alpha=1 so
    // bars stay opaque even when composite-alpha falls back to pre/post-multiplied.
    const int diag = A7zDiagMode();
    {
        VkClearColorValue fill{};
        if (diag == 1)
        {
            // Opaque magenta — full-swapchain solid proves compositor receives the image.
            fill.float32[0] = 1.f;
            fill.float32[1] = 0.f;
            fill.float32[2] = 1.f;
            fill.float32[3] = 1.f;
        }
        else
        {
            fill.float32[0] = 0.f;
            fill.float32[1] = 0.f;
            fill.float32[2] = 0.f;
            fill.float32[3] = 1.f;
        }
        VkImageSubresourceRange rng{};
        rng.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        rng.levelCount = 1;
        rng.layerCount = 1;
        pfn_vkCmdClearColorImage(s_presentCmd, swapImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &fill, 1, &rng);
    }
    auto clampi = [](int v, int lo, int hi) { return std::max(lo, std::min(v, hi)); };
    blit.srcOffsets[0].x = clampi(blit.srcOffsets[0].x, 0, (int)s_efbW);
    blit.srcOffsets[0].y = clampi(blit.srcOffsets[0].y, 0, (int)s_efbH);
    blit.srcOffsets[1].x = clampi(blit.srcOffsets[1].x, 0, (int)s_efbW);
    blit.srcOffsets[1].y = clampi(blit.srcOffsets[1].y, 0, (int)s_efbH);
    if (blit.srcOffsets[1].x <= blit.srcOffsets[0].x) blit.srcOffsets[1].x = blit.srcOffsets[0].x + 1;
    if (blit.srcOffsets[1].y <= blit.srcOffsets[0].y) blit.srcOffsets[1].y = blit.srcOffsets[0].y + 1;

    // A7z guest_stamp: force destination to native 640×480 at (0,0) — the visible failure shape.
    if (diag == 3)
    {
        blit.dstOffsets[0] = { 0, 0, 0 };
        blit.dstOffsets[1] = { std::min(640, (int)ext.width), std::min(480, (int)ext.height), 1 };
    }

    const int presentTs = TsBegin(s_presentCmd, 1);
    if (diag != 1)
    {
        pfn_vkCmdBlitImage(s_presentCmd, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, swapImg,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
    }
    TsEnd(s_presentCmd, presentTs);

    Barrier(s_presentCmd, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    // A7x: blit copies EFB alpha (often 0). Force A=1 before compositing when the
    // swapchain uses a non-OPAQUE composite mode. A138: OPAQUE composite ignores alpha —
    // skip the full-screen opaque-alpha pass (common on desktop NVIDIA/AMD/Intel).
    static int s_noOverlay = -1;
    if (s_noOverlay < 0) s_noOverlay = EnvFlag("SCR_A7Z_NO_OVERLAY");
    const bool needOverlay = !s_noOverlay && Overlay_Ready();
    const bool opaqueComposite =
        Vk_SwapchainCompositeAlpha() == VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    const bool skipOpaqueAlpha =
        Vk_A138PresentOptEnabled() && opaqueComposite && diag != 2;
    const bool needColorAttachment = needOverlay || !skipOpaqueAlpha || diag == 2;

    if (needColorAttachment)
    {
        Barrier(s_presentCmd, swapImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        if (skipOpaqueAlpha)
            s_stats.presentOpaqueSkip++;
        else
        {
            std::string opaqueErr;
            if (!EnsureOpaqueAlphaPass(opaqueErr))
                LOG_WARN("vulkan: opaque-alpha pass unavailable ({})", opaqueErr);
            else
            {
                RecordOpaqueAlpha(s_presentCmd, imageIndex, ext.width, ext.height);
                s_stats.presentOpaqueRecord++;
            }
        }
        if (diag == 2)
            RecordA7zCornerMarkers(s_presentCmd, imageIndex, ext.width, ext.height);
    }
    else
        s_stats.presentOpaqueSkip++;

    // A6f: settings / FPS / toast overlay (ImGui → Vulkan). Leaves swapchain in PRESENT_SRC.
    // A7z: SCR_A7Z_NO_OVERLAY=1 skips ImGui entirely (proves overlay vs game surface).
    bool overlayDrawn = false;
    if (needOverlay)
        overlayDrawn = OverlayVk_Record(s_presentCmd, imageIndex, (float)ext.width, (float)ext.height);
    if (!overlayDrawn)
    {
        if (needColorAttachment)
        {
            Barrier(s_presentCmd, swapImg, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, 0);
        }
        else
        {
            // A138: TRANSFER_DST → PRESENT_SRC directly (no opaque-alpha / overlay).
            Barrier(s_presentCmd, swapImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                    VK_ACCESS_TRANSFER_WRITE_BIT, 0);
        }
    }

    const VkPipelineStageFlags presentWait = needColorAttachment
                                                 ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                                                 : VK_PIPELINE_STAGE_TRANSFER_BIT;

    pfn_vkEndCommandBuffer(s_presentCmd);
    s_stats.presentRecordNs += MonoNs() - trec0;

    std::string subErr;
    VkSemaphore extraWait = (drawSignaledSem && s_efbReadySemPending) ? s_efbReadySem : VK_NULL_HANDLE;
    setStage("submit_present");
    const uint64_t tsub0 = MonoNs();
    Vk_NoteSubmit("present", -1, s_drawsInCb);
    const bool presentOk = Vk_SubmitPresent(s_presentCmd, imageIndex, subErr, presentWait, extraWait);
    s_stats.presentSubmitNs += MonoNs() - tsub0;
    if (extraWait != VK_NULL_HANDLE)
    {
        if (Vk_LastSubmitWaitedExtraSem())
            s_efbReadySemPending = false;
        else if (s_efbReadySemPending)
            consumeEfbReadySem();
    }
    if (!presentOk)
    {
        error = subErr;
        if (subErr.find("(-4)") != std::string::npos) s_deviceLost = true;
        return false;
    }

    // A135: force end wait when A7y dump or GPU timestamp resolve need completed present work.
    // Otherwise defer WaitLastSubmit to the next Present entry (overlaps GX decode).
    const bool a7yDumpEnv = []() {
        const char* d = std::getenv("SCR_A7Y_SWAP_DUMP");
        return d && d[0];
    }();
    // GPU timestamps resolve on the next present's existing entry wait. Forcing a
    // wait here disabled A135 and changed the frame time being measured.
    const bool needEndWait = !s_a135Defer || a7yDumpEnv;
    if (needEndWait)
    {
        setStage("wait_last_submit");
        Vk_WaitLastSubmit();
        const uint64_t endNs = Vk_LastPresentWaitNs();
        s_stats.presentEndWaitNs += endNs;
        s_stats.presentWaitNs += endNs;
        if (Vk_LastPresentAlreadySignaled()) s_stats.presentFenceReady++;
        A7yDumpFinalSwapchain(imageIndex, ext.width, ext.height, sx, sy, sw, sh, lb);
        ResolveGpuTimestamps();
        s_presentCbInFlight = false;
    }
    else
    {
        setStage("defer_wait_last_submit");
        s_presentCbInFlight = true;
        s_stats.presentDeferHits++;
    }
    s_stats.presentCount++;
    s_stats.presentWallNs += MonoNs() - tPresentWall0;
    presentPerfGuard.End();
    NandAutosave_Tick();
    setStage("retire");
    if (s_a4mProf && (s_stats.presentCount % 64ull) == 1ull)
    {
        const double accountedMs =
            (s_stats.presentDrawFlushNs + s_stats.presentDrawKickNs + s_stats.presentAcquireNs +
             s_stats.presentRecordNs + s_stats.presentSubmitNs + s_stats.presentEntryWaitNs +
             s_stats.presentEndWaitNs) /
            1e6;
        LOG_INFO("A4n-present: n={} chain={} async={} drawFlushMs={:.1f} presentWaitMs={:.1f} "
                 "xfUp={} xfDedup={} xfBytes={} xfMemcpyMs={:.1f} descUp={} descHit={} "
                 "gpuEfbMs={:.1f} (n={}) gpuPresentMs={:.1f}",
                 s_stats.presentCount, s_presentChain ? 1 : 0, asyncChain ? 1 : 0,
                 s_stats.presentDrawFlushNs / 1e6, s_stats.presentWaitNs / 1e6, s_stats.xfUploads,
                 s_stats.xfDedupHits, s_stats.xfBytesUploaded, s_stats.xfMemcpyNs / 1e6, s_stats.descUpdates,
                 s_stats.descCacheHits, s_stats.gpuEfbCopyNs / 1e6, s_stats.gpuEfbCopySamples,
                 s_stats.gpuPresentNs / 1e6);
        LOG_INFO("A200-present: wallMs={:.1f} accountedMs={:.1f} gapMs={:.1f} kickMs={:.1f} kickN={}",
                 s_stats.presentWallNs / 1e6, accountedMs, s_stats.presentWallNs / 1e6 - accountedMs,
                 s_stats.presentDrawKickNs / 1e6, s_stats.presentDrawKickCount);
        LOG_INFO("A135-present: defer={} hits={} entryWaitMs={:.1f} endWaitMs={:.1f} fenceReady={} "
                 "presentWaitMs={:.1f} drawFlushMs={:.1f}",
                 s_a135Defer, s_stats.presentDeferHits, s_stats.presentEntryWaitNs / 1e6,
                 s_stats.presentEndWaitNs / 1e6, s_stats.presentFenceReady, s_stats.presentWaitNs / 1e6,
                 s_stats.presentDrawFlushNs / 1e6);
        LOG_INFO("A136-present: early={} submits={} rotateWaitMs={:.1f} midFlush={} drawFlushMs={:.1f} "
                 "chunk={}",
                 EarlyDrawSubmitEnabled() ? 1 : 0, s_stats.earlyDrawSubmit,
                 s_stats.earlyDrawRotateWaitNs / 1e6, s_stats.midFrameFlushes,
                 s_stats.presentDrawFlushNs / 1e6, s_a136EarlyChunk);
        LOG_INFO("A139-present: opt={} chunk={} earlySub={} rotateWaitMs={:.1f} drawFlushMs={:.1f} "
                 "fenceReady={}",
                 NestedDrawOptEnabled() ? 1 : 0, s_a136EarlyChunk, s_stats.earlyDrawSubmit,
                 s_stats.earlyDrawRotateWaitNs / 1e6, s_stats.presentDrawFlushNs / 1e6,
                 s_stats.presentFenceReady);
        LOG_INFO("A138-present: opt={} opaqueSkip={} opaqueRec={} acqMs={:.1f} recMs={:.1f} subMs={:.1f} "
                 "drawFlushMs={:.1f} drawKickMs={:.1f} kickN={} acqReady={}/{} syncSkip={} syncCaps={} "
                 "composite=0x{:x}",
                 Vk_A138PresentOptEnabled() ? 1 : 0, s_stats.presentOpaqueSkip, s_stats.presentOpaqueRecord,
                 s_stats.presentAcquireNs / 1e6, s_stats.presentRecordNs / 1e6, s_stats.presentSubmitNs / 1e6,
                 s_stats.presentDrawFlushNs / 1e6, s_stats.presentDrawKickNs / 1e6, s_stats.presentDrawKickCount,
                 Vk_AcquireInFlightReadyHits(), Vk_AcquireInFlightWaits(), Vk_SyncSwapchainSkipHits(),
                 Vk_SyncSwapchainCapsQueries(), (unsigned)Vk_SwapchainCompositeAlpha());
        LOG_INFO("A5l-present: draws={} drawMs={:.1f} shMs={:.1f} xfMs={:.1f} texMs={:.1f} descMs={:.1f} "
                 "copyMs={:.1f} pipeMs={:.1f} recMs={:.1f} flushWaitMs={:.1f} midFlush={} "
                 "stickyFull={} stickyPart={} stickyMiss={} descUp={} "
                 "pipeSkip={} descSkip={} vpSkip={} scSkip={} pipeHit={} pipeMiss={} drawOpt={}",
                 s_stats.draws, s_stats.drawEntryNs / 1e6, s_stats.drawShaderNs / 1e6,
                 s_stats.drawXfNs / 1e6, s_stats.drawTexNs / 1e6, s_stats.drawDescNs / 1e6,
                 s_stats.drawCopyNs / 1e6, s_stats.drawPipeNs / 1e6, s_stats.drawRecordNsEx / 1e6,
                 s_stats.drawFlushWaitNs / 1e6, s_stats.midFrameFlushes, s_stats.descStickyFull,
                 s_stats.descStickyPartial, s_stats.descStickyMiss, s_stats.descUpdates,
                 s_stats.bindPipeSkip, s_stats.bindDescSkip, s_stats.bindVpSkip, s_stats.bindScissorSkip,
                 s_stats.pipelineHits, s_stats.pipelineMisses, DrawOptEnabled() ? 1 : 0);
        {
            const uint64_t descBindOps = s_stats.bindDescSkip + s_stats.draws;
            LOG_INFO("A175-present: descSkip={} draws={} descSkipPct={:.1f}%", s_stats.bindDescSkip,
                     s_stats.draws,
                     s_stats.draws ? (100.0 * (double)s_stats.bindDescSkip / (double)s_stats.draws)
                                   : 0.0);
            (void)descBindOps;
        }
        LOG_INFO("A5m-present: vbMiB={:.1f} ibMiB={:.1f} copyMs={:.1f} vbPad={} peakVbMiB={:.1f} "
                 "peakIbMiB={:.1f} arenaMiB={} flushGeom={} flushXf={} flushDesc={} "
                 "geomSoft={} geomFull={} flushWaitMs={:.1f} midFlush={} geomOpt={}",
                 s_stats.geomVbBytes / (1024.0 * 1024.0), s_stats.geomIbBytes / (1024.0 * 1024.0),
                 s_stats.drawCopyNs / 1e6, s_stats.geomVbPad, s_stats.geomVbPeak / (1024.0 * 1024.0),
                 s_stats.geomIbPeak / (1024.0 * 1024.0), (unsigned)(s_arenaBytes / (1024u * 1024u)),
                 s_stats.flushGeom, s_stats.flushXf, s_stats.flushDesc, s_stats.flushGeomSoft,
                 s_stats.flushGeomFull, s_stats.drawFlushWaitNs / 1e6, s_stats.midFrameFlushes,
                 GeomStreamOptEnabled() ? 1 : 0);
        LOG_INFO("A123-present: xfRingMiB={} peakSlots={} flushXf={} flushWaitMs={:.1f} xfMs={:.1f} "
                 "up={} upMiB={:.1f} xfRingOpt={}",
                 (unsigned)(s_stats.xfRingBytes / (1024u * 1024u)), s_stats.xfPeakSlots, s_stats.flushXf,
                 s_stats.drawFlushWaitNs / 1e6, s_stats.drawXfNs / 1e6, s_stats.xfUploads,
                 s_stats.xfBytesUploaded / (1024.0 * 1024.0), XfRingOptEnabled() ? 1 : 0);
        LOG_INFO("A5n-present: lookups={} cleanSkip={} slotLook={} hashN={} hashMiB={:.1f} hashMs={:.1f} "
                 "memcmpN={} memcmpMiB={:.1f} memcmpMs={:.1f} prepMs={:.1f} memcpyMs={:.1f} "
                 "up={} upMiB={:.1f} dedup={} drHit={} drMiss={} fullFb={} "
                 "bind={} bindReuse={} peakSlots={} xfMs={:.1f} drawMs={:.1f} xfOpt={}",
                 s_stats.xfStateLookups, s_stats.xfCleanSkips, s_stats.xfSlotLookups,
                 s_stats.xfHashCalls, s_stats.xfHashBytes / (1024.0 * 1024.0), s_stats.xfHashNs / 1e6,
                 s_stats.xfMemcmpCalls, s_stats.xfMemcmpBytes / (1024.0 * 1024.0),
                 s_stats.xfMemcmpNs / 1e6, s_stats.xfPrepNs / 1e6, s_stats.xfMemcpyNs / 1e6,
                 s_stats.xfUploads, s_stats.xfBytesUploaded / (1024.0 * 1024.0), s_stats.xfDedupHits,
                 s_stats.xfDirtyRangeHits, s_stats.xfDirtyRangeMisses, s_stats.xfFullCompareFallbacks,
                 s_stats.xfBindCount, s_stats.xfBindReuse, s_stats.xfPeakSlots,
                 s_stats.drawXfNs / 1e6, s_stats.drawEntryNs / 1e6, XfUploadOptEnabled() ? 1 : 0);
        LOG_INFO("A130-present: patchUp={} patchMiB={:.1f} fullShadow={} hostCopyMiB={:.1f} "
                 "memcpyMs={:.1f} xfMs={:.1f} up={} upMiB={:.1f} dirtyPatch={}",
                 s_stats.xfShadowPatchUploads, s_stats.xfShadowPatchBytes / (1024.0 * 1024.0),
                 s_stats.xfShadowFullCopies, s_stats.xfHostCopyBytes / (1024.0 * 1024.0),
                 s_stats.xfMemcpyNs / 1e6, s_stats.drawXfNs / 1e6, s_stats.xfUploads,
                 s_stats.xfBytesUploaded / (1024.0 * 1024.0), XfDirtyPatchEnabled() ? 1 : 0);
        LOG_INFO("A131-present: geomMemcpy={} vbCopyMs={:.1f} ibCopyMs={:.1f} copyMs={:.1f} "
                 "drawMs={:.1f} copySmall={} copyLarge={} maxCopy={}",
                 GeomMemcpyEnabled() ? 1 : 0, s_stats.geomVbCopyNs / 1e6, s_stats.geomIbCopyNs / 1e6,
                 s_stats.drawCopyNs / 1e6, s_stats.drawEntryNs / 1e6, s_stats.geomCopySmall,
                 s_stats.geomCopyLarge, s_stats.geomMaxCopy);
        LOG_INFO("A132-present: geomBaseBind={} vbSkip={} ibSkip={} vbBase={} ibBase={} fallback={} "
                 "recMs={:.1f} drawMs={:.1f}",
                 GeomBaseBindEnabled() ? 1 : 0, s_stats.bindVbSkip, s_stats.bindIbSkip, s_stats.bindVbBase,
                 s_stats.bindIbBase, s_stats.geomBaseBindFallback, s_stats.drawRecordNsEx / 1e6,
                 s_stats.drawEntryNs / 1e6);
        LOG_INFO("A5o-present: shHashMs={:.1f} shLookMs={:.1f} shCompMs={:.1f} shStickHit={} shStickMiss={} "
                 "pipeKeyMs={:.1f} pipeLookMs={:.1f} pipeCreateMs={:.1f} pipeStickHit={} pipeStickMiss={} "
                 "pipeHit={} pipeMiss={} vbCopyMs={:.1f} ibCopyMs={:.1f} copySmall={} copyLarge={} "
                 "maxCopy={} shMs={:.1f} pipeMs={:.1f} copyMs={:.1f} drawMs={:.1f} shPipeOpt={} geomCopyOpt={}",
                 s_stats.shKeyHashNs / 1e6, s_stats.shLookupNs / 1e6, s_stats.shCompileNs / 1e6,
                 s_stats.shStickyHit, s_stats.shStickyMiss, s_stats.pipeKeyNs / 1e6,
                 s_stats.pipeLookupNs / 1e6, s_stats.pipeCreateNs / 1e6, s_stats.pipeStickyHit,
                 s_stats.pipeStickyMiss, s_stats.pipelineHits, s_stats.pipelineMisses,
                 s_stats.geomVbCopyNs / 1e6, s_stats.geomIbCopyNs / 1e6, s_stats.geomCopySmall,
                 s_stats.geomCopyLarge, s_stats.geomMaxCopy, s_stats.drawShaderNs / 1e6,
                 s_stats.drawPipeNs / 1e6, s_stats.drawCopyNs / 1e6, s_stats.drawEntryNs / 1e6,
                 ShaderPipeOptEnabled() ? 1 : 0, GeomCopyOptEnabled() ? 1 : 0);
        LOG_INFO("A5p-present: shCmpMs={:.1f} shHashSkip={} shLastHit={} shLastMiss={} "
                 "pipeLastHit={} pipeLastMiss={} pipeCacheLoadMs={:.1f} pipeCacheSaveMs={:.1f} "
                 "cacheLoadB={} cacheSaveB={} cacheOk={} cacheRej={} cacheCreates={} "
                 "shHashMs={:.1f} shLookMs={:.1f} pipeLookMs={:.1f} pipeCreateMs={:.1f} "
                 "drawMs={:.1f} lookOpt={} pipeCacheOpt={}",
                 s_stats.shKeyCmpNs / 1e6, s_stats.shHashSkip, s_stats.shLastHit, s_stats.shLastMiss,
                 s_stats.pipeLastHit, s_stats.pipeLastMiss, s_stats.pipeCacheLoadNs / 1e6,
                 s_stats.pipeCacheSaveNs / 1e6, s_stats.pipeCacheBytesLoaded, s_stats.pipeCacheBytesSaved,
                 s_stats.pipeCacheAccepted, s_stats.pipeCacheRejected, s_stats.pipeCacheCreateUses,
                 s_stats.shKeyHashNs / 1e6, s_stats.shLookupNs / 1e6, s_stats.pipeLookupNs / 1e6,
                 s_stats.pipeCreateNs / 1e6, s_stats.drawEntryNs / 1e6,
                 ShaderLookupOptEnabled() ? 1 : 0, PipelineCacheOptEnabled() ? 1 : 0);
        // Persist dirty pipeline cache infrequently (not every draw); survives timeout kills.
        if (s_pipelineCache && s_pipelineCacheDirty && (s_stats.presentCount % 256ull) == 1ull)
            SavePipelineCacheLocked();
    }
    // A5b: emit decode/direct counters without requiring A4n present profiling.
    if (GfxNative_ProfEnabled() && (s_stats.presentCount % 64ull) == 1ull)
    {
        GfxNative_LogStats("present");
        VkGx_LogA119Stats("present");
        VkGx_LogA120Stats("present");
        VkGx_LogA121Stats("present");
        VkGx_LogA125Stats("present");
        VkGx_LogA128Stats("present");
        VkGx_LogA163Stats("present");
        VkGx_LogA164Stats("present");
    }
    // A5q: destroy retired tex/EFB images only after every frame-slot fence that may
    // still sample them has signaled. Retiring after WaitLastSubmit alone (present
    // fence) raced in-flight draw CBs → flicker / missing textured geometry.
    // Wait the newest draw submit, not just fr.fence: after an early-submit rotate fr can
    // be an idle slot while the real last submit still reads the shared arenas below.
    // The wait must come before the arena/descriptor-pool resets.
    if (!fr.recording)
    {
        const VkResult wr = WaitLastDrawSubmit(5ull * 1000ull * 1000ull * 1000ull);
        if (wr == VK_TIMEOUT)
        {
            LOG_ERROR("A4m: draw fence wait TIMEOUT after present (chain={} pendingSem={})",
                      s_presentChain ? 1 : 0, s_efbReadySemPending ? 1 : 0);
            error = "present draw-fence timeout";
            s_deviceLost = true;
            return false;
        }
    }
    ResetFrameDescriptors();
    s_dynUboPos = 0;
    s_xfRingPos = 0;
    s_xfUploaded = false;
    s_xfLastHash = 0;
    s_xfLastOff = 0;
    s_xfLastBytes = 0;
    s_xfLastGen = 0;
    s_xfPrevBindOff = ~0ull;
    s_stagingPos = 0;
    ResetInlineCopyBudget();
    // A sampler reset asked for by the settings UI during this present: all draw CBs are
    // done after this wait, so the old samplers can go. Descriptor sets were reset above.
    const bool samplerReset = !fr.recording && s_samplerResetPending.exchange(false);
    if (samplerReset || !s_texRetire.empty() || !s_efbCopyRetire.empty())
        WaitAllFrameFences();
    if (samplerReset)
        DestroyCachedSamplersLocked();
    RetireEfbCopyEntries();
    s_frameIdx = (s_frameIdx + 1) % kFrames;
    return true;
}

bool VkGx_SaveEfbBmp(int sx, int sy, int sw, int sh, const char* path, std::string& error)
{
    std::lock_guard lk(s_mu);
    if (!s_active || !path || !path[0])
    {
        error = "VkGx_SaveEfbBmp: inactive or empty path";
        return false;
    }
    const int x0 = sx * s_scale, y0 = sy * s_scale;
    const int w = std::max(1, sw * s_scale), h = std::max(1, sh * s_scale);
    if (x0 < 0 || y0 < 0 || x0 + w > (int)s_efbW || y0 + h > (int)s_efbH)
    {
        error = "VkGx_SaveEfbBmp: region out of EFB";
        return false;
    }
    const VkDeviceSize rowPitch = ((VkDeviceSize)w * 4 + 255) & ~VkDeviceSize(255);
    const VkDeviceSize bytes = rowPitch * (VkDeviceSize)h;
    Buf staging{};
    if (!CreateBuf(staging, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
    {
        error = "VkGx_SaveEfbBmp: staging alloc failed";
        return false;
    }
    FrameSlot& fr = s_frames[s_frameIdx];
    if (fr.recording)
    {
        EndEfbPass(fr);
        CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
        fr.recording = false;
        InvalidateStickyDesc(); // A81: draw CB ended — next draw CB must rebind
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &fr.cmd;
        LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
        MarkFrameSubmitted(fr);
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
    }
    else
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);

    pfn_vkResetFences(Vk_GetDevice(), 1, &fr.fence);
    s_frameFenceSubmitted[s_frameIdx] = false;
    pfn_vkResetCommandBuffer(fr.cmd, 0);
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    pfn_vkBeginCommandBuffer(fr.cmd, &bi);
    Barrier(fr.cmd, s_efbColor.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.bufferRowLength = (uint32_t)(rowPitch / 4);
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageOffset = { x0, y0, 0 };
    region.imageExtent = { (uint32_t)w, (uint32_t)h, 1 };
    pfn_vkCmdCopyImageToBuffer(fr.cmd, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, staging.buf, 1, &region);
    Barrier(fr.cmd, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fr.cmd;
    LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
    MarkFrameSubmitted(fr);
    pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);

    // Write 24-bit BMP (BGR). EFB is B8G8R8A8_UNORM — byte order B,G,R,A on little-endian.
    const int rowBytes = ((w * 3 + 3) & ~3);
    std::vector<uint8_t> bmp(54 + (size_t)rowBytes * h);
    auto* hdr = bmp.data();
    hdr[0] = 'B';
    hdr[1] = 'M';
    const uint32_t fileSize = (uint32_t)bmp.size();
    memcpy(hdr + 2, &fileSize, 4);
    const uint32_t offBits = 54;
    memcpy(hdr + 10, &offBits, 4);
    const uint32_t dib = 40;
    memcpy(hdr + 14, &dib, 4);
    memcpy(hdr + 18, &w, 4);
    const int32_t hm = -h; // top-down
    memcpy(hdr + 22, &hm, 4);
    const uint16_t planes = 1, bpp = 24;
    memcpy(hdr + 26, &planes, 2);
    memcpy(hdr + 28, &bpp, 2);
    for (int y = 0; y < h; y++)
    {
        const uint8_t* src = (const uint8_t*)staging.mapped + (size_t)y * rowPitch;
        uint8_t* dst = bmp.data() + 54 + (size_t)y * rowBytes;
        for (int x = 0; x < w; x++)
        {
            dst[x * 3 + 0] = src[x * 4 + 0]; // B
            dst[x * 3 + 1] = src[x * 4 + 1]; // G
            dst[x * 3 + 2] = src[x * 4 + 2]; // R
        }
    }
    DestroyBuf(staging);
    FILE* f = fopen(path, "wb");
    if (!f)
    {
        error = "fopen failed";
        return false;
    }
    fwrite(bmp.data(), 1, bmp.size(), f);
    fclose(f);
    return true;
}

VkGxStats VkGx_Stats()
{
    VkGxStats st = s_stats;
    const VkSpvCompileStats spv = VkSpv_Stats();
    st.spvCompileOk = spv.compileOk;
    st.spvCompileFail = spv.compileFail;
    // Disk SPIR-V cache hits contribute to reported shader cache hits.
    st.shaderCacheHits += spv.cacheHits;
    st.shaderCacheMisses += spv.cacheMisses;
    return st;
}
void VkGx_ResetStats()
{
    s_stats = {};
    s_irHashCache = {};
    VkSpv_ResetStats();
}

bool VkGx_GeomOnlyDrawEnabled() { return GeomOnlyDrawEnabled(); }

void VkGx_LogA163Stats(const char* tag)
{
    const uint64_t ops = s_stats.geomOnlyHit + s_stats.geomOnlyMiss;
    LOG_INFO("A163-{}: opt={} geomOnlyHit={} geomOnlyMiss={} geomOnlyPct={:.1f}% "
             "shMs={:.1f} texMs={:.1f} pipeMs={:.1f} xfMs={:.1f} descMs={:.1f} copyMs={:.1f} "
             "recMs={:.1f} drawMs={:.1f} draws={}",
             tag ? tag : "stats", GeomOnlyDrawEnabled() ? 1 : 0, s_stats.geomOnlyHit,
             s_stats.geomOnlyMiss, ops ? (100.0 * (double)s_stats.geomOnlyHit / (double)ops) : 0.0,
             s_stats.drawShaderNs / 1e6, s_stats.drawTexNs / 1e6, s_stats.drawPipeNs / 1e6,
             s_stats.drawXfNs / 1e6, s_stats.drawDescNs / 1e6, s_stats.drawCopyNs / 1e6,
             s_stats.drawRecordNsEx / 1e6, s_stats.drawEntryNs / 1e6, s_stats.draws);
}

bool VkGx_XfGenSkipEnabled() { return XfGenSkipEnabled(); }

void VkGx_LogA164Stats(const char* tag)
{
    const uint64_t xfOps = s_stats.xfUploads + s_stats.xfGenSkip + s_stats.xfCleanSkips;
    LOG_INFO("A164-{}: opt={} xfGenSkip={} xfUp={} xfClean={} xfGenSkipPct={:.1f}% "
             "xfMemcpyMs={:.1f} xfMs={:.1f} draws={}",
             tag ? tag : "stats", XfGenSkipEnabled() ? 1 : 0, s_stats.xfGenSkip, s_stats.xfUploads,
             s_stats.xfCleanSkips,
             xfOps ? (100.0 * (double)s_stats.xfGenSkip / (double)xfOps) : 0.0,
             s_stats.xfMemcpyNs / 1e6, s_stats.drawXfNs / 1e6, s_stats.draws);
}

bool VkGx_VkExecOptEnabled() { return VkExecOptEnabled(); }

void VkGx_LogA119Stats(const char* tag)
{
    const uint64_t hashOps = s_stats.shIrPtrHashSkip + s_stats.shIrPtrHashMiss;
    LOG_INFO("A119-{}: execDrawMs={:.1f} shMs={:.1f} shHashMs={:.1f} irPtrSkip={} irPtrMiss={} "
             "irPtrSkipPct={:.1f}% descMs={:.1f} texMs={:.1f} copyMs={:.1f} recMs={:.1f} "
             "xfMs={:.1f} pipeMs={:.1f} flushWaitMs={:.1f} pipeSkip={} vpSkip={} scSkip={} "
             "stickyFull={} stickyPart={} draws={}",
             tag ? tag : "stats", s_stats.drawEntryNs / 1e6, s_stats.drawShaderNs / 1e6,
             s_stats.shKeyHashNs / 1e6, s_stats.shIrPtrHashSkip, s_stats.shIrPtrHashMiss,
             hashOps ? (100.0 * (double)s_stats.shIrPtrHashSkip / (double)hashOps) : 0.0,
             s_stats.drawDescNs / 1e6, s_stats.drawTexNs / 1e6, s_stats.drawCopyNs / 1e6,
             s_stats.drawRecordNsEx / 1e6, s_stats.drawXfNs / 1e6, s_stats.drawPipeNs / 1e6,
             s_stats.drawFlushWaitNs / 1e6, s_stats.bindPipeSkip, s_stats.bindVpSkip,
             s_stats.bindScissorSkip, s_stats.descStickyFull, s_stats.descStickyPartial, s_stats.draws);
}

bool VkGx_VkDescriptorOptEnabled() { return VkDescriptorOptEnabled(); }

void VkGx_LogA120Stats(const char* tag)
{
    const uint64_t stickyOps =
        s_stats.descStickyFull + s_stats.descStickyPartial + s_stats.descStickyMiss;
    LOG_INFO("A120-{}: descMs={:.1f} serMs={:.1f} allocMs={:.1f} updateMs={:.1f} "
             "stickyFull={} stickyPart={} stickyMiss={} stickyFullPct={:.1f}% "
             "descUp={} uboBulk={} drawMs={:.1f} execDrawMs={:.1f} draws={}",
             tag ? tag : "stats", s_stats.drawDescNs / 1e6, s_stats.descSerializeNs / 1e6,
             s_stats.descAllocNs / 1e6, s_stats.descUpdateNs / 1e6, s_stats.descStickyFull,
             s_stats.descStickyPartial, s_stats.descStickyMiss,
             stickyOps ? (100.0 * (double)s_stats.descStickyFull / (double)stickyOps) : 0.0,
             s_stats.descUpdates, s_stats.descUboBulkCopy, s_stats.drawEntryNs / 1e6,
             s_stats.drawEntryNs / 1e6, s_stats.draws);
}

bool VkGx_VkTextureOptEnabled() { return VkTextureOptEnabled(); }

void VkGx_LogA121Stats(const char* tag)
{
    const uint64_t stickyOps = s_stats.texStickyHit + s_stats.texStickyMiss;
    LOG_INFO("A121-{}: texMs={:.1f} lookMs={:.1f} upMs={:.1f} efbMs={:.1f} sampMs={:.1f} "
             "stickyHit={} stickyMiss={} stickyPct={:.1f}% cacheHit={} cacheHashMiss={} "
             "texUp={} efbLook={} descMs={:.1f} drawMs={:.1f} draws={}",
             tag ? tag : "stats", s_stats.drawTexNs / 1e6, s_stats.texLookupNs / 1e6,
             s_stats.texUploadNs / 1e6, s_stats.texEfbNs / 1e6, s_stats.texSampNs / 1e6,
             s_stats.texStickyHit, s_stats.texStickyMiss,
             stickyOps ? (100.0 * (double)s_stats.texStickyHit / (double)stickyOps) : 0.0,
             s_stats.texCacheHits, s_stats.texCacheHashMiss, s_stats.texUploads,
             s_stats.texEfbLookups, s_stats.drawDescNs / 1e6, s_stats.drawEntryNs / 1e6,
             s_stats.draws);
}

bool VkGx_XfDynamicSsboEnabled() { return XfDynamicSsboEnabled(); }

void VkGx_LogA125Stats(const char* tag)
{
    const uint64_t stickyOps =
        s_stats.descStickyFull + s_stats.descStickyPartial + s_stats.descStickyMiss;
    LOG_INFO("A125-{}: xfDyn={} descMs={:.1f} updateMs={:.1f} stickyPart={} stickyMiss={} "
             "stickyPartPct={:.1f}% descUp={} descHit={} drawMs={:.1f} draws={}",
             tag ? tag : "stats", XfDynamicSsboEnabled() ? 1 : 0, s_stats.drawDescNs / 1e6,
             s_stats.descUpdateNs / 1e6, s_stats.descStickyPartial, s_stats.descStickyMiss,
             stickyOps ? (100.0 * (double)s_stats.descStickyPartial / (double)stickyOps) : 0.0,
             s_stats.descUpdates, s_stats.descCacheHits, s_stats.drawEntryNs / 1e6, s_stats.draws);
}

bool VkGx_DescParamGenStickyEnabled() { return DescParamGenStickyEnabled(); }

void VkGx_LogA128Stats(const char* tag)
{
    const uint64_t stickyOps =
        s_stats.descStickyFull + s_stats.descStickyPartial + s_stats.descStickyMiss;
    LOG_INFO("A128-{}: paramGen={} stickyFull={} stickyPart={} stickyMiss={} "
             "stickyFullPct={:.1f}% serMs={:.1f} descMs={:.1f} uboBulk={} drawMs={:.1f} draws={}",
             tag ? tag : "stats", DescParamGenStickyEnabled() ? 1 : 0, s_stats.descStickyFull,
             s_stats.descStickyPartial, s_stats.descStickyMiss,
             stickyOps ? (100.0 * (double)s_stats.descStickyFull / (double)stickyOps) : 0.0,
             s_stats.descSerializeNs / 1e6, s_stats.drawDescNs / 1e6, s_stats.descUboBulkCopy,
             s_stats.drawEntryNs / 1e6, s_stats.draws);
}

VkGxLastDrawInfo VkGx_LastDrawInfo() { return s_lastDraw; }

void VkGx_NoteGxCompatDraw()
{
    s_stats.gxCompatDraws++;
}

void VkGx_NoteUnsupported(const char* op)
{
    if (!op) return;
    auto& c = s_unsupCounts[op];
    if (c < 8)
        LOG_WARN("vulkan gx: unsupported op '{}' (count {})", op, c + 1);
    c++;
    s_stats.unsupportedOps++;
}

// A147: default on. EFB copy/clear rectangles are guest 10-bit fields and can
// extend past the 640×528 image. An unclamped blit or clear is a color-target
// write NVIDIA reports as Xid 13 WIDTH CT, then VK_ERROR_DEVICE_LOST on the
// next vkQueueSubmit (often the present). SCR_A147_GPU_FAULT_FIX=0 disables.
static bool A147GpuFaultFixEnabled()
{
    static int on = -1;
    if (on < 0)
    {
        const char* e = std::getenv("SCR_A147_GPU_FAULT_FIX");
        on = (e && e[0] == '0') ? 0 : 1;
    }
    return on != 0;
}

static void ClampToEfb(int32_t& x0, int32_t& y0, int32_t& x1, int32_t& y1)
{
    int a = x0, b = y0, c = x1, d = y1;
    A147ClampPixelSpan((int)s_efbW, (int)s_efbH, a, b, c, d);
    x0 = a;
    y0 = b;
    x1 = c;
    y1 = d;
}

// Record region snap + format convert into an already-begun command buffer.
// Caller owns EFB-pass state (must EndEfbPass first) and submission/retirement.
static void RecordEfbCopyCommands(FrameSlot& fr, const NativeEfbCopyRequest& req, EfbCopyCacheEntry& entry,
                                  uint32_t rw, uint32_t rh, int box)
{
    const int tsQ = TsBegin(fr.cmd, 0);
    int gsx = req.sx, gsy = req.sy, gsw = req.sw, gsh = req.sh;
    if (A147GpuFaultFixEnabled())
        A147ClampGuestRect(kEfbW, kEfbH, gsx, gsy, gsw, gsh);
    const float u0 = (float)gsx / (float)kEfbW, v0 = (float)gsy / (float)kEfbH;
    const float u1 = (float)(gsx + gsw) / (float)kEfbW, v1 = (float)(gsy + gsh) / (float)kEfbH;
    int32_t rx0 = gsx * s_scale, ry0 = gsy * s_scale;
    int32_t rx1 = (gsx + gsw) * s_scale, ry1 = (gsy + gsh) * s_scale;
    ClampToEfb(rx0, ry0, rx1, ry1);

    Barrier(fr.cmd, s_efbColor.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    Barrier(fr.cmd, s_efbColorSnap.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageBlit cblit{};
    cblit.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cblit.srcSubresource.layerCount = 1;
    cblit.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    cblit.dstSubresource.layerCount = 1;
    cblit.srcOffsets[0] = { rx0, ry0, 0 };
    cblit.srcOffsets[1] = { rx1, ry1, 1 };
    cblit.dstOffsets[0] = { rx0, ry0, 0 };
    cblit.dstOffsets[1] = { rx1, ry1, 1 };
    if (rx1 > rx0 && ry1 > ry0)
        pfn_vkCmdBlitImage(fr.cmd, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_efbColorSnap.img,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &cblit, VK_FILTER_NEAREST);

    Barrier(fr.cmd, s_efbDepth.img, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    Barrier(fr.cmd, s_efbDepthSnap.img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
            VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy dc{};
    dc.srcSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    dc.srcSubresource.layerCount = 1;
    dc.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    dc.dstSubresource.layerCount = 1;
    dc.srcOffset = { rx0, ry0, 0 };
    dc.dstOffset = { rx0, ry0, 0 };
    dc.extent = { (uint32_t)std::max(0, rx1 - rx0), (uint32_t)std::max(0, ry1 - ry0), 1 };
    if (dc.extent.width && dc.extent.height)
        pfn_vkCmdCopyImage(fr.cmd, s_efbDepth.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_efbDepthSnap.img,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &dc);

    Barrier(fr.cmd, s_efbColorSnap.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    Barrier(fr.cmd, s_efbDepthSnap.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);

    Barrier(fr.cmd, s_efbColor.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    Barrier(fr.cmd, s_efbDepth.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            VK_IMAGE_ASPECT_DEPTH_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);

    const VkImageLayout destOld =
        entry.genId ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    const VkPipelineStageFlags destSrcSt =
        entry.genId ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    const VkAccessFlags destSrcA = entry.genId ? VK_ACCESS_SHADER_READ_BIT : 0;
    Barrier(fr.cmd, entry.img.img, destOld, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT,
            destSrcSt, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, destSrcA,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);

    CopyUtilUbo pc{};
    // Vulkan NDC Y+ is down; D3D util uses {-1,1,1,-1} (Y+ up). Match D3D texture
    // orientation so EFB-sampled meshes are not vertically flipped vs the HUD.
    pc.rect[0] = -1.0f;
    pc.rect[1] = -1.0f;
    pc.rect[2] = 1.0f;
    pc.rect[3] = 1.0f;
    pc.uv[0] = u0;
    pc.uv[1] = v0;
    pc.uv[2] = u1;
    pc.uv[3] = v1;
    pc.color[0] = (float)box;
    pc.params[1] = (float)s_scale;
    pc.params[2] = 1.0f / (float)kEfbW;
    pc.params[3] = 1.0f / (float)kEfbH;
    pc.iparams[0] = (int32_t)req.fmt;
    pc.iparams[1] = (req.intensity && req.fmt < 4) ? 1 : 0;
    pc.iparams[2] = req.depthSrc ? 1 : 0;
    pc.iparams[3] = req.half ? 1 : 0;

    VkRenderPassBeginInfo rp{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
    rp.renderPass = s_copyPass;
    rp.framebuffer = entry.fb;
    rp.renderArea.extent = { rw, rh };
    pfn_vkCmdBeginRenderPass(fr.cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);
    pfn_vkCmdBindPipeline(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_copyPipe);
    pfn_vkCmdBindDescriptorSets(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_copyLayout, 0, 1, &s_copySet, 0, nullptr);
    pfn_vkCmdPushConstants(fr.cmd, s_copyLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof(pc), &pc);
    VkViewport vp{ 0, 0, (float)rw, (float)rh, 0, 1 };
    pfn_vkCmdSetViewport(fr.cmd, 0, 1, &vp);
    VkRect2D sc{ { 0, 0 }, { rw, rh } };
    pfn_vkCmdSetScissor(fr.cmd, 0, 1, &sc);
    pfn_vkCmdDraw(fr.cmd, 4, 1, 0, 0);
    pfn_vkCmdEndRenderPass(fr.cmd);
    // A81: copy pass binds s_copyPipe + a (often small) viewport/scissor. A5l sticky
    // still mirrors the previous GX draw — without invalidation the next draw may skip
    // rebinds and keep drawing with the copy pipeline / copy scissor (black rect).
    InvalidateStickyDesc();

    Barrier(fr.cmd, entry.img.img, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_ASPECT_COLOR_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    TsEnd(fr.cmd, tsQ);
}

bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest& req, std::string& error)
{
    std::lock_guard lk(s_mu);
    if (!s_active)
    {
        error = "VkGx inactive";
        return false;
    }
    if (s_deviceLost)
    {
        error = "vulkan device previously lost";
        return false;
    }
    if (req.sw <= 0 || req.sh <= 0 || !req.destKey)
    {
        error = "invalid efb copy request";
        return false;
    }

    NativeEfbCopyRequest src = req;
    if (A147GpuFaultFixEnabled() && !A147ClampGuestRect(kEfbW, kEfbH, src.sx, src.sy, src.sw, src.sh))
        return true;

    const uint32_t tw = src.half ? (uint32_t)std::max(1, src.sw / 2) : (uint32_t)src.sw;
    const uint32_t th = src.half ? (uint32_t)std::max(1, src.sh / 2) : (uint32_t)src.sh;
    // Same bloom pyramid as the D3D path: those copies stay native so the
    // bright shape is averaged away instead of stored at the internal scale.
    const bool bloom = !src.half && s_scale > 1 &&
                       ((tw == 160 && th == 120) || (tw == 80 && th == 60) || (tw == 40 && th == 30) ||
                        (tw == 20 && th == 15));
    const uint32_t rw = (src.half || bloom) ? tw : tw * (uint32_t)s_scale;
    const uint32_t rh = (src.half || bloom) ? th : th * (uint32_t)s_scale;
    const int box = src.half ? std::max(1, s_scale) * 2 : (bloom ? std::max(1, s_scale) : 1);
    {
        A147CopyRec& c = s_a147Copies[s_a147CopyN++ % 16];
        c.rw = rw;
        c.rh = rh;
        c.sx = (uint32_t)std::max(0, req.sx);
        c.sy = (uint32_t)std::max(0, req.sy);
        c.sw = (uint32_t)std::max(0, req.sw);
        c.sh = (uint32_t)std::max(0, req.sh);
        c.half = req.half ? 1u : 0u;
        c.serial = Vk_PresentSerial();
    }
    const uint32_t key = EfbCopyKey(req.destKey);
    const uint64_t regionPixels =
        (uint64_t)std::max(1, src.sw * s_scale) * (uint64_t)std::max(1, src.sh * s_scale);

    static int s_forceSync = -1;
    static int s_prof = -1;
    if (s_forceSync < 0)
    {
        s_forceSync = EnvFlag("SCR_A4L_EFB_SYNC");
        s_prof = EnvFlag("SCR_A4L_EFB_PROF");
        if (s_forceSync)
            LOG_INFO("A4l: SCR_A4L_EFB_SYNC=1 — per-copy fence wait (A4f/A4k baseline)");
        else
            LOG_INFO("A4l: GPU-ordered inline EFB copies (budget {} copies / {} Mpx); "
                     "SCR_A4L_EFB_SYNC=1 restores sync path",
                     kMaxInlineCopiesPerCb, (unsigned)(kMaxInlineCopyPixelsPerCb / (1024ull * 1024ull)));
        if (s_prof) LOG_INFO("A4l: SCR_A4L_EFB_PROF=1 — per-copy timing in vulkan gx stats");
    }

    FrameSlot& fr = s_frames[s_frameIdx];
    const uint64_t tCopy0 = MonoNs();

    auto finishMeta = [&](EfbCopyCacheEntry& entry, bool synced) {
        entry.genId = s_efbCopyGen++;
        // A7m: fingerprint must be sealed at the compatibility boundary. No PhysPtr here.
        // Missing fingerprint ⇒ ramSize=0 ⇒ cross-frame lookups miss (safe).
        if (req.hasRamFingerprint && req.ramSize != 0)
        {
            entry.ramSize = req.ramSize;
            entry.ramHash = req.ramHash;
        }
        else
        {
            entry.ramSize = 0;
            entry.ramHash = 0;
        }
        entry.hashedFrame = req.gxFrame;
        s_stats.efbCopies++;
        if (synced) s_stats.efbCopySynced++;
        else s_stats.efbCopyInline++;
        s_stats.efbCopyBytes += (uint64_t)rw * rh * 4u;
        s_inlineCopiesSinceSubmit++;
        s_inlineCopyPixelsSinceSubmit += regionPixels;
    };

    // --- Legacy sync path (A4f/A4k): drain, dedicated CB, CPU wait every copy. ---
    if (s_forceSync)
    {
        if (!DrainFrameSlot(fr, error, true)) return false;
        const uint64_t tw0 = MonoNs();
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
        s_stats.efbCopyFenceWaits++;
        s_stats.efbCopyFenceWaitNs += MonoNs() - tw0;
        pfn_vkResetFences(Vk_GetDevice(), 1, &fr.fence);
        pfn_vkResetCommandBuffer(fr.cmd, 0);
        VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        if (pfn_vkBeginCommandBuffer(fr.cmd, &bi) != VK_SUCCESS)
        {
            error = "efb-copy BeginCommandBuffer failed";
            return false;
        }
        fr.recording = true;
    OpenCbTimestamp(fr.cmd);
        fr.inEfbPass = false;

        EfbCopyCacheEntry& entry = s_efbCopyCache[key];
        if (!EnsureEfbCopyDest(entry, rw, rh, tw, th))
        {
            error = "efb-copy dest alloc failed";
            return false;
        }
        const uint64_t tr0 = MonoNs();
        RecordEfbCopyCommands(fr, src, entry, rw, rh, box);
        s_stats.efbCopyRecordNs += MonoNs() - tr0;

        CloseCbTimestamp(fr.cmd); pfn_vkEndCommandBuffer(fr.cmd);
        fr.recording = false;
        VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
        si.commandBufferCount = 1;
        si.pCommandBuffers = &fr.cmd;
        const uint64_t ts0 = MonoNs();
        VkResult sr = LoadDev<PFN_vkQueueSubmit>("vkQueueSubmit")(Vk_GetGraphicsQueue(), 1, &si, fr.fence);
        s_stats.efbCopySubmitNs += MonoNs() - ts0;
        if (sr != VK_SUCCESS)
        {
            if (sr == VK_ERROR_DEVICE_LOST) s_deviceLost = true;
            error = "efb-copy submit failed";
            return false;
        }
        MarkFrameSubmitted(fr);
        const uint64_t tw1 = MonoNs();
        pfn_vkWaitForFences(Vk_GetDevice(), 1, &fr.fence, VK_TRUE, UINT64_MAX);
        s_stats.efbCopyFenceWaits++;
        s_stats.efbCopyFenceWaitNs += MonoNs() - tw1;
        finishMeta(entry, true);
        ResetInlineCopyBudget();
        return true;
    }

    // --- A4l default: GPU-ordered inline copy in the live draw CB (no per-copy wait). ---
    // A4h TDR came from unbounded full-EFB blits in one CB; we keep region snaps and a
    // soft-flush budget (submit+wait once when count/pixels trip) instead of waiting every copy.
    if (fr.recording && (s_inlineCopiesSinceSubmit >= kMaxInlineCopiesPerCb ||
                         s_inlineCopyPixelsSinceSubmit + regionPixels > kMaxInlineCopyPixelsPerCb ||
                         s_efbCopyRetire.size() >= 48))
    {
        if (!SoftSubmitContinue(fr, error, true)) return false;
    }
    else if (!fr.recording)
        ResetInlineCopyBudget();

    if (!EnsureFrameRecording(fr, error)) return false;
    EndEfbPass(fr);

    EfbCopyCacheEntry& entry = s_efbCopyCache[key];
    // Size churn defers old image destroy to RetireEfbCopyEntries (after GPU wait) —
    // no mid-copy SoftSubmitContinue solely for realloc.
    if (!EnsureEfbCopyDest(entry, rw, rh, tw, th))
    {
        error = "efb-copy dest alloc failed";
        return false;
    }
    const uint64_t tr1 = MonoNs();
    RecordEfbCopyCommands(fr, src, entry, rw, rh, box);
    s_stats.efbCopyRecordNs += MonoNs() - tr1;
    finishMeta(entry, false);

    if (s_prof && (s_stats.efbCopies % 2048ull) == 1ull)
    {
        LOG_INFO("A4l-efb: copies={} inline={} sync={} softFlush={} fenceWaits={} "
                 "fenceMs={:.1f} recordMs={:.1f} submitMs={:.1f} budget={}/{}px last={}x{} fmt={}",
                 s_stats.efbCopies, s_stats.efbCopyInline, s_stats.efbCopySynced, s_stats.efbCopySoftFlushes,
                 s_stats.efbCopyFenceWaits, s_stats.efbCopyFenceWaitNs / 1e6, s_stats.efbCopyRecordNs / 1e6,
                 s_stats.efbCopySubmitNs / 1e6, s_inlineCopiesSinceSubmit, s_inlineCopyPixelsSinceSubmit, req.sw,
                 req.sh, req.fmt);
    }
    (void)tCopy0;
    return true;
}

bool VkGx_QueryEfbCopyMeta(uint32_t destKey, uint32_t& outRamSize, uint32_t& outHashedFrame,
                           uint32_t& outW, uint32_t& outH)
{
    std::lock_guard lk(s_mu);
    const uint32_t key = EfbCopyKey(destKey);
    if (!key) return false;
    auto it = s_efbCopyCache.find(key);
    if (it == s_efbCopyCache.end() || !it->second.img.view) return false;
    outRamSize = it->second.ramSize;
    outHashedFrame = it->second.hashedFrame;
    outW = it->second.w;
    outH = it->second.h;
    return true;
}

bool VkGx_LookupEfbCopy(const NativeEfbCopyLookup& look, VkImageView& outView, uint32_t& outW,
                        uint32_t& outH)
{
    std::lock_guard lk(s_mu);
    return LookupEfbCopyLocked(look, outView, outW, outH);
}

void VkGx_InvalidateEfbCopy(uint32_t destAddr)
{
    std::lock_guard lk(s_mu);
    const uint32_t key = EfbCopyKey(destAddr);
    if (!key) return;
    auto it = s_efbCopyCache.find(key);
    if (it == s_efbCopyCache.end()) return;
    FrameSlot& fr = s_frames[s_frameIdx];
    if (fr.recording)
    {
        std::string err;
        DrainFrameSlot(fr, err);
    }
    else
        WaitLastDrawSubmit(UINT64_MAX); // fr may be idle after an early-submit rotate
    DestroyEfbCopyEntry(it->second);
    s_efbCopyCache.erase(it);
}

bool VkGx_TexCacheValid(uint64_t key, uint64_t contentHash)
{
    if (!contentHash) return false;
    auto it = s_texCache.find(key);
    return it != s_texCache.end() && it->second.img.view != VK_NULL_HANDLE && it->second.hash == contentHash;
}

bool VkGx_TexCacheHas(uint64_t key)
{
    // Key-only is unsafe for A5k skip-decode; treat as miss so callers re-hash via Valid.
    (void)key;
    return false;
}

void VkGx_GpuTiming(uint64_t& drawNs, uint32_t& drawN, uint64_t& efbNs, uint32_t& efbN,
                    uint64_t& presentNs, uint32_t& presentN)
{
    drawNs = s_stats.gpuDrawNs;
    drawN = (uint32_t)s_stats.gpuDrawSamples;
    efbNs = s_stats.gpuEfbCopyNs;
    efbN = (uint32_t)s_stats.gpuEfbCopySamples;
    presentNs = s_stats.gpuPresentNs;
    presentN = (uint32_t)s_stats.gpuPresentSamples;
}
