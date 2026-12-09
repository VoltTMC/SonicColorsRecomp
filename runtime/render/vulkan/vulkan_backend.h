#pragma once
// A7u — Native Vulkan backend public interface.
//
// Consumes sealed host-native rendering requests only. Must not include private
// GX protocol headers (gx_state, FIFO, BP/CP/XF) or mutable g_gx.
#include "vk_device.h"
#include "../native_operations.h"

#include <cstdint>
#include <string>

struct NativeDrawPacket;
namespace NativeRender
{
struct FrameCommand;
struct Frame;
}

struct VkGxInitOptions
{
    int efbScale = 1; // internal_scale
    bool enableValidation = false;
};

bool VkGx_Init(const VkGxInitOptions& opt, std::string& error);
void VkGx_Shutdown();
bool VkGx_IsActive();
void VkGx_ResetSamplers();

bool VkGx_DrawPacket(const NativeDrawPacket& packet, std::string& error);
// A181: sticky pipe/desc/vb/ib + XF SSBO + A136 — used by A190 A4A after building an
// ephemeral packet from live GxImmediateDraw (no Seal/Assemble). GX POD stays in gx/vk.
bool VkGx_DrawIndexedImmediate(const NativeDrawPacket& packet, std::string& error);
// A190 live entry: runtime/render/gx_immediate_draw.h + gx/vk/vk_gx_compat.cpp.
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error);
bool VkGx_ExecuteFrame(const NativeRender::Frame& frame, std::string& error);

bool VkGx_ClearEfb(int x0, int y0, int x1, int y1, float r, float g, float b, float a, float depth,
                   bool clearColor, bool clearDepth, std::string& error);
bool VkGx_PresentXfb(int sx, int sy, int sw, int sh, std::string& error);
bool VkGx_SaveEfbBmp(int sx, int sy, int sw, int sh, const char* path, std::string& error);

// A7u: native EFB copy request (no GfxEfbCopyRequest / guest VA).
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest& req, std::string& error);

bool VkGx_QueryEfbCopyMeta(uint32_t destKey, uint32_t& outRamSize, uint32_t& outHashedFrame,
                           uint32_t& outW, uint32_t& outH);
bool VkGx_LookupEfbCopy(const NativeEfbCopyLookup& look, VkImageView& outView, uint32_t& outW,
                        uint32_t& outH);
void VkGx_InvalidateEfbCopy(uint32_t destKey);

bool VkGx_TexCacheValid(uint64_t key, uint64_t contentHash);
bool VkGx_TexCacheHas(uint64_t key);

struct VkGxStats
{
    uint64_t draws = 0;
    uint64_t vertices = 0;
    uint64_t indices = 0;
    uint64_t uploadBytes = 0;
    uint64_t bufferAllocs = 0;
    uint64_t pipelineHits = 0;
    uint64_t pipelineMisses = 0;
    uint64_t shaderModules = 0;
    uint64_t shaderCacheHits = 0;
    uint64_t shaderCacheMisses = 0;
    uint64_t spvCompileOk = 0;
    uint64_t spvCompileFail = 0;
    uint64_t texUploads = 0;
    uint64_t texCacheHits = 0;
    uint64_t texCacheHashMiss = 0;
    uint64_t efbCopies = 0;
    uint64_t efbCopyBytes = 0;
    uint64_t efbLookupAttempts = 0;
    uint64_t efbLookupHits = 0;
    uint64_t efbLookupMisses = 0;
    uint64_t efbFreshSameFrame = 0;
    uint64_t efbFreshFpMatch = 0;
    uint64_t efbFreshFpMismatch = 0;
    uint64_t efbFreshNoFp = 0;
    uint64_t texMipUploads = 0;
    uint64_t unsupportedOps = 0;
    uint64_t xfUploads = 0;
    uint64_t xfRingWraps = 0;
    uint64_t xfRingHighWater = 0;
    uint64_t xfRingBytes = 0;
    uint64_t efbCopyInline = 0;
    uint64_t efbCopySynced = 0;
    uint64_t efbCopySoftFlushes = 0;
    uint64_t efbCopyFenceWaits = 0;
    uint64_t efbCopyFenceWaitNs = 0;
    uint64_t efbCopyRecordNs = 0;
    uint64_t efbCopySubmitNs = 0;
    uint64_t xfDedupHits = 0;
    uint64_t xfBytesUploaded = 0;
    uint64_t presentDrawFlushNs = 0;
    uint64_t presentDrawKickNs = 0;    // A200: EndEfbPass+QueueSubmit at Present (excl. fence wait)
    uint64_t presentDrawKickCount = 0; // A200: presents that closed a live draw CB
    uint64_t presentWallNs = 0;        // A200: full PresentXfb wall (excl. lock wait)
    uint64_t presentWaitNs = 0;
    uint64_t presentEntryWaitNs = 0;   // A135: WaitLastSubmit at next Present entry (deferred)
    uint64_t presentEndWaitNs = 0;     // A135: WaitLastSubmit still taken at Present end
    uint64_t presentDeferHits = 0;     // A135: presents that skipped end WaitLastSubmit
    uint64_t presentFenceReady = 0;    // A135: GetFenceStatus already-signaled hits
    uint64_t earlyDrawSubmit = 0;      // A136: non-blocking mid-frame draw submits
    uint64_t earlyDrawRotateWaitNs = 0; // A136: waits only when recycling a busy frame slot
    // A138: PresentXfb exclusive stage timers + opaque-alpha skip.
    uint64_t presentAcquireNs = 0;       // Vk_AcquireImage wall (incl. inFlight wait + WSI sync)
    uint64_t presentRecordNs = 0;        // present CB record (barriers/clear/blit/opaque/overlay)
    uint64_t presentSubmitNs = 0;        // Vk_SubmitPresent wall
    uint64_t presentOpaqueSkip = 0;      // A138: opaque-alpha pass skipped (OPAQUE composite)
    uint64_t presentOpaqueRecord = 0;    // opaque-alpha pass recorded
    uint64_t presentCount = 0;
    uint64_t drawRecordNs = 0;
    uint64_t descUpdates = 0;
    uint64_t gpuEfbCopyNs = 0;
    uint64_t gpuEfbCopySamples = 0;
    uint64_t gpuDrawNs = 0;
    uint64_t gpuDrawSamples = 0;
    uint64_t gpuPresentNs = 0;
    uint64_t gpuPresentSamples = 0;
    uint64_t xfMemcpyNs = 0;
    uint64_t xfHashNs = 0;
    uint64_t xfDirtyPatches = 0;
    uint64_t xfShadowPatchUploads = 0; // A130: lastCpu dirty-patched (not full shadow memcpy)
    uint64_t xfShadowPatchBytes = 0;   // A130: bytes copied into lastCpu on patch path
    uint64_t xfShadowFullCopies = 0;   // A130: full lastCpu refreshes
    uint64_t xfHostCopyBytes = 0;      // A130: total host memcpy volume (dst + shadow)
    uint64_t xfBytesAvoided = 0;
    uint64_t descCacheHits = 0;
    uint64_t descCacheMisses = 0;
    uint64_t descUpdateNs = 0;
    uint64_t descAllocNs = 0;
    uint64_t drawEntryNs = 0;
    uint64_t drawShaderNs = 0;
    uint64_t drawXfNs = 0;
    uint64_t drawTexNs = 0;
    uint64_t drawDescNs = 0;
    uint64_t drawCopyNs = 0;
    uint64_t drawPipeNs = 0;
    uint64_t drawRecordNsEx = 0;
    uint64_t drawFlushWaitNs = 0;
    uint64_t descStickyFull = 0;
    uint64_t descStickyPartial = 0;
    uint64_t descStickyMiss = 0;
    // A163: geom-only early entry (skip sh/tex/pipe resolve when CB sticky hot).
    uint64_t geomOnlyHit = 0;
    uint64_t geomOnlyMiss = 0;
    // A164: skipped XF ring uploads when xfGeneration already matches last GPU slot.
    uint64_t xfGenSkip = 0;
    uint64_t bindPipeSkip = 0;
    uint64_t bindDescSkip = 0; // A175: skip vkCmdBindDescriptorSets when set+dyn offs match
    uint64_t bindVpSkip = 0;
    uint64_t bindScissorSkip = 0;
    uint64_t bindVbSkip = 0;   // A132: skipped BindVertexBuffers (base sticky)
    uint64_t bindIbSkip = 0;   // A132: skipped BindIndexBuffer (base sticky)
    uint64_t bindVbBase = 0;   // A132: base VB binds issued
    uint64_t bindIbBase = 0;   // A132: base IB binds issued
    uint64_t geomBaseBindFallback = 0; // A132: per-draw offset bind (alignment/overflow)
    uint64_t midFrameFlushes = 0;
    uint64_t geomVbBytes = 0;
    uint64_t geomIbBytes = 0;
    uint64_t geomVbCopies = 0;
    uint64_t geomIbCopies = 0;
    uint64_t geomVbPad = 0;
    uint64_t geomVbPeak = 0;
    uint64_t geomIbPeak = 0;
    uint64_t geomArenaBytes = 0;
    uint64_t flushGeom = 0;
    uint64_t flushXf = 0;
    uint64_t flushDesc = 0;
    uint64_t flushGeomSoft = 0;
    uint64_t flushGeomFull = 0;
    uint64_t xfStateLookups = 0;
    uint64_t xfCleanSkips = 0;
    uint64_t xfSlotLookups = 0;
    uint64_t xfHashCalls = 0;
    uint64_t xfHashBytes = 0;
    uint64_t xfMemcmpCalls = 0;
    uint64_t xfMemcmpBytes = 0;
    uint64_t xfMemcmpNs = 0;
    uint64_t xfPrepNs = 0;
    uint64_t xfDirtyRangeHits = 0;
    uint64_t xfDirtyRangeMisses = 0;
    uint64_t xfFullCompareFallbacks = 0;
    uint64_t xfBindCount = 0;
    uint64_t xfBindReuse = 0;
    uint64_t xfSlotReuse = 0;
    uint64_t xfPeakSlots = 0;
    uint64_t xfGenRecorded = 0;
    uint64_t shKeyHashNs = 0;
    uint64_t shLookupNs = 0;
    uint64_t shCompileNs = 0;
    uint64_t shStickyHit = 0;
    uint64_t shStickyMiss = 0;
    uint64_t pipeKeyNs = 0;
    uint64_t pipeLookupNs = 0;
    uint64_t pipeCreateNs = 0;
    uint64_t pipeStickyHit = 0;
    uint64_t pipeStickyMiss = 0;
    uint64_t geomVbCopyNs = 0;
    uint64_t geomIbCopyNs = 0;
    uint64_t geomCopySmall = 0;
    uint64_t geomCopyLarge = 0;
    uint64_t geomMaxCopy = 0;
    uint64_t shKeyCmpNs = 0;
    uint64_t shHashSkip = 0;
    uint64_t shLastHit = 0;
    uint64_t shLastMiss = 0;
    // A119: skipped FNV of interned Program vs/ps when Program* matches last draw
    uint64_t shIrPtrHashSkip = 0;
    uint64_t shIrPtrHashMiss = 0;
    // A120: descriptor UBO serialize / sticky path diagnostics
    uint64_t descSerializeNs = 0;   // SerializeVertex/Fragment + dynUbo memcpy (excl. sticky-full)
    uint64_t descUboBulkCopy = 0;   // bulk layout memcpy into dynUbo
    uint64_t descBindSkip = 0;      // reserved / diagnostic (bind skip not shipped)
    // A121: texture resolve substages (nested in drawTexNs) + CB-local sticky
    uint64_t texLookupNs = 0;       // texCache map find (excl. sticky hit)
    uint64_t texUploadNs = 0;       // staging + CreateImg + barriers + copy
    uint64_t texEfbNs = 0;          // EFB-copy lookup
    uint64_t texSampNs = 0;         // GetOrCreateSampler
    uint64_t texEfbLookups = 0;
    uint64_t texStickyHit = 0;
    uint64_t texStickyMiss = 0;
    // A87: sealed NativeShader IR path vs diagnostic GX-key fallback
    uint64_t a87NativeIr = 0;
    uint64_t a87GxFallback = 0;
    uint64_t a87MissingIrSkip = 0; // FromGxKeys failed at seal (same population as a7fFail)
    uint64_t pipeLastHit = 0;
    uint64_t pipeLastMiss = 0;
    uint64_t pipeCacheLoadNs = 0;
    uint64_t pipeCacheSaveNs = 0;
    uint64_t pipeCacheBytesLoaded = 0;
    uint64_t pipeCacheBytesSaved = 0;
    uint64_t pipeCacheAccepted = 0;
    uint64_t pipeCacheRejected = 0;
    uint64_t pipeCacheCreateUses = 0;
    uint64_t texRetireQueued = 0;
    uint64_t texRetireDestroyed = 0;
    uint64_t efbRetireQueued = 0;
    uint64_t efbRetireDestroyed = 0;
    uint64_t texGenerations = 0;
    uint64_t retireWaitAll = 0;
    uint64_t shutdownDrains = 0;
    // A7u: architecture-boundary diagnostics
    uint64_t backendInits = 0;
    uint64_t backendInitFails = 0;
    uint64_t gxCompatDraws = 0; // draws that entered via GX GfxDrawBatch adapter
};
VkGxStats VkGx_Stats();
void VkGx_ResetStats();

// A163: SCR_A163_GEOM_ONLY_DRAW — skip shader/tex/pipe resolve when A5l/A5o/A121 sticky
// is already hot for the same sealed Program*/Pipeline*. Default ON.
bool VkGx_GeomOnlyDrawEnabled();
void VkGx_LogA163Stats(const char* tag);

// A164: SCR_A164_XF_GEN_SKIP — skip XF ring upload when xfGeneration matches last GPU slot.
// Default ON. SealXf reuse also clears xfDirty for the same gen.
bool VkGx_XfGenSkipEnabled();
void VkGx_LogA164Stats(const char* tag);

// A119: SCR_A119_VK_EXEC_OPT — skip FNV IR hashing when interned Program* unchanged. Default ON.
bool VkGx_VkExecOptEnabled();
void VkGx_LogA119Stats(const char* tag);

// A120: SCR_A120_VK_DESCRIPTOR_OPT — bulk dynUbo serialize + skip sticky params/bindings
// bookkeeping (partial DescCacheKey set reuse retained; full sticky traded). Default ON.
bool VkGx_VkDescriptorOptEnabled();
void VkGx_LogA120Stats(const char* tag);

// A121: SCR_A121_VK_TEXTURE_OPT — CB-local sticky image-view+sampler reuse. Default ON.
bool VkGx_VkTextureOptEnabled();
void VkGx_LogA121Stats(const char* tag);

// A125: SCR_A125_XF_DYNAMIC_SSBO — XF as STORAGE_BUFFER_DYNAMIC; DescCacheKey omits xfOff
// so sticky/partial descriptor reuse survives XF ring slot changes. Default ON.
bool VkGx_XfDynamicSsboEnabled();
void VkGx_LogA125Stats(const char* tag);

// A128: SCR_A128_DESC_PARAM_GEN_STICKY — full sticky via sealed paramGeneration. Default ON.
bool VkGx_DescParamGenStickyEnabled();
void VkGx_LogA128Stats(const char* tag);

// A130: SCR_A130_XF_DIRTY_PATCH — on XF ring upload, refresh s_xfLastCpu via dirty-range
// patch when A5n dirty metadata is valid (GPU slot still always copied from xfmem). Default ON.
bool VkGx_XfDirtyPatchEnabled();
void VkGx_LogA130Stats(const char* tag);

// A131: SCR_A131_GEOM_MEMCPY — libc memcpy for VB/IB ring uploads (replaces A5o staged loop). Default ON.
bool VkGx_GeomMemcpyEnabled();
void VkGx_LogA131Stats(const char* tag);

// A132: SCR_A132_GEOM_BASE_BIND — bind VB/IB at buffer base once; DrawIndexed firstIndex/vertexOffset.
// Default ON.
bool VkGx_GeomBaseBindEnabled();
void VkGx_LogA132Stats(const char* tag);

struct VkGxLastDrawInfo
{
    uint64_t drawId = 0;
    int frameSlot = -1;
    uint64_t xfBindOffset = 0;
    uint64_t xfSlotBytes = 0;
    uint64_t xfGeneration = 0;
    uint64_t xfBufHandle = 0;
    uint64_t descSetHandle = 0;
    uint64_t pipelineHandle = 0;
    uint64_t fenceHandle = 0;
    bool fenceSubmitted = false;
    uint64_t vsKeyHash = 0;
    uint64_t psKeyHash = 0;
};
VkGxLastDrawInfo VkGx_LastDrawInfo();

bool VkGx_DrawOptEnabled();
bool VkGx_GeomStreamOptEnabled();
bool VkGx_XfUploadOptEnabled();
bool VkGx_XfRingOptEnabled(); // A123: SCR_A123_XF_RING default ON (64 MiB XF SSBO)
bool VkGx_ShaderPipeOptEnabled();
bool VkGx_GeomCopyOptEnabled();
bool VkGx_ShaderLookupOptEnabled();
bool VkGx_PipelineCacheOptEnabled();

void VkGx_NoteUnsupported(const char* op);
void VkGx_NoteGxCompatDraw();
