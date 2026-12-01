#pragma once
// A4e TEV: native Vulkan GX draw path (generated TEV shaders, multi-texture).
#include "../gfx_draw.h"
#include "vk_device.h"

#include <cstdint>
#include <string>

struct VkGxInitOptions
{
    int efbScale = 1; // internal_scale
    bool enableValidation = false;
};

bool VkGx_Init(const VkGxInitOptions& opt, std::string& error);
void VkGx_Shutdown();
bool VkGx_IsActive();
// A6f: drop sampler cache so launcher anisotropy changes apply on next bind.
void VkGx_ResetSamplers();

// A7l: record one sealed NativeDrawPacket (no per-draw submit). Authoritative draw API.
struct NativeDrawPacket;
bool VkGx_DrawPacket(const NativeDrawPacket& packet, std::string& error);

// A7r: execute one sealed NativeRender::FrameCommand (Sync; no GX state).
namespace NativeRender { struct FrameCommand; struct Frame; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error);
bool VkGx_ExecuteFrame(const NativeRender::Frame& frame, std::string& error);
// Compatibility: assemble packet from an already-sealed GfxDrawBatch, then DrawPacket.
bool VkGx_Draw(const GfxDrawBatch& batch, std::string& error);

// Clear a rectangle of the EFB (native GX pixels × scale).
bool VkGx_ClearEfb(int x0, int y0, int x1, int y1, float r, float g, float b, float a, float depth,
                   bool clearColor, bool clearDepth, std::string& error);

// Copy EFB region to swapchain and present (XFB path). Coordinates in native GX pixels.
bool VkGx_PresentXfb(int sx, int sy, int sw, int sh, std::string& error);

// A4e: synchronous EFB readback to a 24-bit BMP (native GX coords × scale). For --shots / comparisons.
bool VkGx_SaveEfbBmp(int sx, int sy, int sw, int sh, const char* path, std::string& error);

// A4f/A7e: EFB → texture (GfxEfbCopyRequest in gfx_draw.h). Prefer sealed ram fingerprint.
bool VkGx_CopyEfbToTexture(const GfxEfbCopyRequest& req, std::string& error);

// A7m: query cached EFB-copy metadata without touching guest RAM (for boundary hashing).
struct NativeEfbCopyLookup;
bool VkGx_QueryEfbCopyMeta(uint32_t destKey, uint32_t& outRamSize, uint32_t& outHashedFrame,
                           uint32_t& outW, uint32_t& outH);
// Lookup with host-sealed freshness (NativeEfbCopyLookup). Never hashes guest RAM.
bool VkGx_LookupEfbCopy(const NativeEfbCopyLookup& look, VkImageView& outView, uint32_t& outW,
                        uint32_t& outH);
void VkGx_InvalidateEfbCopy(uint32_t destAddr);

// A5k/A5q: live cache entry with matching content hash (D3D-style invalidation).
// Prefer this over key-only checks — guest RAM reuse at the same EA must reupload.
bool VkGx_TexCacheValid(uint64_t key, uint64_t contentHash);
// Deprecated key-only probe retained for call-site migration; always false if hash unknown.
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
    uint64_t texCacheHits = 0;       // A5q: content-hash validated reuse
    uint64_t texCacheHashMiss = 0;   // A5q: key hit but guest contents changed
    uint64_t efbCopies = 0;
    uint64_t efbCopyBytes = 0;
    // A7m: EFB lookup freshness (host-sealed fingerprints; no guest PhysPtr in VK)
    uint64_t efbLookupAttempts = 0;
    uint64_t efbLookupHits = 0;
    uint64_t efbLookupMisses = 0;
    uint64_t efbFreshSameFrame = 0;
    uint64_t efbFreshFpMatch = 0;
    uint64_t efbFreshFpMismatch = 0;
    uint64_t efbFreshNoFp = 0; // cross-frame miss because entry/look lacks fingerprint
    uint64_t texMipUploads = 0;
    uint64_t unsupportedOps = 0;
    // A4h: XF SSBO ring diagnostics
    uint64_t xfUploads = 0;
    uint64_t xfRingWraps = 0;
    uint64_t xfRingHighWater = 0; // bytes
    uint64_t xfRingBytes = 0;     // capacity
    // A4k/A4l: inline = recorded into the live draw CB (GPU-ordered, no per-copy CPU wait).
    // sync = legacy path that DrainFrameSlot + submit + CPU WaitForFences per copy
    // (SCR_A4L_EFB_SYNC=1, or soft-flush budget drain counted separately below).
    uint64_t efbCopyInline = 0;
    uint64_t efbCopySynced = 0;
    // A4l profiling (always counted; detailed logs via SCR_A4L_EFB_PROF=1)
    uint64_t efbCopySoftFlushes = 0;     // budget-driven DrainFrameSlot during copy path
    uint64_t efbCopyFenceWaits = 0;      // CPU WaitForFences attributed to EFB-copy path
    uint64_t efbCopyFenceWaitNs = 0;     // total CPU ns blocked on those waits
    uint64_t efbCopyRecordNs = 0;        // CPU ns recording copy commands (excl. waits)
    uint64_t efbCopySubmitNs = 0;        // CPU ns in queue submit for sync copies
    // A4m frame-pipeline
    uint64_t xfDedupHits = 0;            // XF ring slots reused (identical content)
    uint64_t xfBytesUploaded = 0;        // memcpy bytes into XF ring
    uint64_t presentDrawFlushNs = 0;     // CPU wait on draw fence before present (legacy path)
    uint64_t presentWaitNs = 0;          // CPU WaitLastSubmit after present
    uint64_t presentCount = 0;
    uint64_t drawRecordNs = 0;           // CPU time in VkGx_Draw body (approx)
    uint64_t descUpdates = 0;
    // A4m GPU timestamps (SCR_A4M_GPU_TS=1); 0 when unsupported / disabled
    uint64_t gpuEfbCopyNs = 0;           // sum of timed EFB-copy regions
    uint64_t gpuEfbCopySamples = 0;
    uint64_t gpuPresentNs = 0;           // sum of timed present blit CBs
    uint64_t gpuPresentSamples = 0;
    // A4n: XF / descriptor CPU attribution
    uint64_t xfMemcpyNs = 0;
    uint64_t xfHashNs = 0;
    uint64_t xfDirtyPatches = 0;         // uploads that patched a dirty range onto prior slot
    uint64_t xfBytesAvoided = 0;         // bytes skipped via dedup or dirty-only path
    uint64_t descCacheHits = 0;          // reused set (textures+XF); UBO via dynamic offsets
    uint64_t descCacheMisses = 0;
    uint64_t descUpdateNs = 0;
    uint64_t descAllocNs = 0;
    // A5l: exclusive VkGx_Draw stage CPU (ns); not GPU time.
    uint64_t drawEntryNs = 0;            // whole VkGx_Draw wall
    uint64_t drawShaderNs = 0;
    uint64_t drawXfNs = 0;
    uint64_t drawTexNs = 0;
    uint64_t drawDescNs = 0;
    uint64_t drawCopyNs = 0;             // VB/IB host memcpy
    uint64_t drawPipeNs = 0;
    uint64_t drawRecordNsEx = 0;         // bind + draw cmd recording (excl. above)
    uint64_t drawFlushWaitNs = 0;        // mid-draw flushFrame fence waits
    uint64_t descStickyFull = 0;         // A5l: reuse set+dyn offs (VS/PS identical)
    uint64_t descStickyPartial = 0;      // A5l: reuse set, new UBO slots
    uint64_t descStickyMiss = 0;         // A5l: full UpdateDescriptorSets
    uint64_t bindPipeSkip = 0;
    uint64_t bindVpSkip = 0;
    uint64_t bindScissorSkip = 0;
    uint64_t midFrameFlushes = 0;
    // A5m: geometry streaming / mid-frame flush classification
    uint64_t geomVbBytes = 0;            // vertex bytes memcpy'd
    uint64_t geomIbBytes = 0;            // index bytes memcpy'd
    uint64_t geomVbCopies = 0;
    uint64_t geomIbCopies = 0;
    uint64_t geomVbPad = 0;              // alignment padding bytes
    uint64_t geomVbPeak = 0;             // peak vbPos within a recording window
    uint64_t geomIbPeak = 0;
    uint64_t geomArenaBytes = 0;         // per-slot VB (and IB) capacity
    uint64_t flushGeom = 0;              // mid-frame flush: VB/IB capacity
    uint64_t flushXf = 0;                // mid-frame flush: XF ring
    uint64_t flushDesc = 0;              // mid-frame flush: dynUbo / descriptor pool
    uint64_t flushGeomSoft = 0;          // A5m: geom flush preserved XF/desc arenas
    uint64_t flushGeomFull = 0;          // geom flush that still full-reset (fallback)
    // A5n: XF upload path exclusive staging (CPU only; not GPU execution).
    uint64_t xfStateLookups = 0;         // draws that evaluate XF upload need
    uint64_t xfCleanSkips = 0;           // !dirty && already uploaded
    uint64_t xfSlotLookups = 0;          // entered uploadXfSlot
    uint64_t xfHashCalls = 0;
    uint64_t xfHashBytes = 0;
    uint64_t xfMemcmpCalls = 0;
    uint64_t xfMemcmpBytes = 0;
    uint64_t xfMemcmpNs = 0;
    uint64_t xfPrepNs = 0;               // payload prep excluding hash/memcmp/memcpy body
    uint64_t xfDirtyRangeHits = 0;       // A5n: identical dirty-range ⇒ reuse slot
    uint64_t xfDirtyRangeMisses = 0;     // A5n: dirty-range differed ⇒ upload
    uint64_t xfFullCompareFallbacks = 0; // A5n: 0/0 or invalid range ⇒ hash+memcmp
    uint64_t xfBindCount = 0;            // times s_xfBindOffset committed for a draw
    uint64_t xfBindReuse = 0;            // bind offset unchanged vs prior draw in CB
    uint64_t xfSlotReuse = 0;            // dedup hits (alias of content reuse)
    uint64_t xfPeakSlots = 0;            // peak (ringPos / slotBytes) in recording window
    uint64_t xfGenRecorded = 0;          // last generation stored on uploaded slot (stat snapshot)
    // A5o: exclusive shader/pipeline + geometry-copy staging (CPU only).
    uint64_t shKeyHashNs = 0;            // VSKey/PSKey fingerprint
    uint64_t shLookupNs = 0;             // module cache map find (excl. compile)
    uint64_t shCompileNs = 0;            // GLSL gen + SPIR-V + vkCreateShaderModule
    uint64_t shStickyHit = 0;            // A5o: reused last in-CB modules
    uint64_t shStickyMiss = 0;
    uint64_t pipeKeyNs = 0;              // PipeKey construction
    uint64_t pipeLookupNs = 0;           // pipeline map find
    uint64_t pipeCreateNs = 0;           // vkCreateGraphicsPipelines
    uint64_t pipeStickyHit = 0;          // A5o: reused last in-CB pipeline object
    uint64_t pipeStickyMiss = 0;
    uint64_t geomVbCopyNs = 0;           // exclusive VB memcpy
    uint64_t geomIbCopyNs = 0;           // exclusive IB memcpy
    uint64_t geomCopySmall = 0;          // copies with payload < 256 B (vb or ib each)
    uint64_t geomCopyLarge = 0;          // copies with payload >= 256 B
    uint64_t geomMaxCopy = 0;            // max single VB or IB payload this window
    // A5p: warm lookup + persistent VkPipelineCache (CPU only).
    uint64_t shKeyCmpNs = 0;             // last-key memcmp (VS+PS)
    uint64_t shHashSkip = 0;             // HashKeyBytes skipped via last-key hit
    uint64_t shLastHit = 0;              // 4-slot last-hash module hit (sticky miss)
    uint64_t shLastMiss = 0;
    uint64_t pipeLastHit = 0;            // 4-slot last PipeKey hit
    uint64_t pipeLastMiss = 0;
    uint64_t pipeCacheLoadNs = 0;
    uint64_t pipeCacheSaveNs = 0;
    uint64_t pipeCacheBytesLoaded = 0;
    uint64_t pipeCacheBytesSaved = 0;
    uint64_t pipeCacheAccepted = 0;      // load validated + CreatePipelineCache ok
    uint64_t pipeCacheRejected = 0;      // missing/corrupt/incompatible/create fail
    uint64_t pipeCacheCreateUses = 0;    // vkCreateGraphicsPipelines with non-null cache
    // A7q: fence-aware retirement / generation tracking
    uint64_t texRetireQueued = 0;        // RAM tex images queued for deferred destroy
    uint64_t texRetireDestroyed = 0;     // destroyed after WaitAllFrameFences
    uint64_t efbRetireQueued = 0;
    uint64_t efbRetireDestroyed = 0;
    uint64_t texGenerations = 0;         // publish/replace generation counter
    uint64_t retireWaitAll = 0;          // times WaitAllFrameFences ran for retire
    uint64_t shutdownDrains = 0;         // DeviceWaitIdle + retire drain on shutdown
};
VkGxStats VkGx_Stats();
void VkGx_ResetStats();

// A5q RCA: last DrawIndexed bind/upload identity (for SCR_A5Q_DRAW_DUMP JSONL).
struct VkGxLastDrawInfo
{
    uint64_t drawId = 0;
    int frameSlot = -1;
    uint64_t xfBindOffset = 0;
    uint64_t xfSlotBytes = 0;
    uint64_t xfGeneration = 0;
    uint64_t xfBufHandle = 0;      // VkBuffer as uint64
    uint64_t descSetHandle = 0;    // VkDescriptorSet as uint64
    uint64_t pipelineHandle = 0;   // VkPipeline as uint64
    uint64_t fenceHandle = 0;      // frame-slot fence governing reuse
    bool fenceSubmitted = false;
    uint64_t vsKeyHash = 0;
    uint64_t psKeyHash = 0;
};
VkGxLastDrawInfo VkGx_LastDrawInfo();

// A5l: SCR_A5L_VULKAN_DRAW_OPT=1 — sticky in-CB descriptor reuse + bind skip. Default off.
bool VkGx_DrawOptEnabled();

// A5m: SCR_A5M_VULKAN_GEOMETRY_STREAM_OPT=1 — geom-only mid-frame reclaim + larger rings.
// Default off. Must be set before VkGx_Init for arena size to take effect.
bool VkGx_GeomStreamOptEnabled();

// A5n: SCR_A5N_VULKAN_XF_UPLOAD_OPT=1 — dirty-range fast-reject + full exact confirm vs
// CPU shadow; no hot-path hash. Default off. Preserves A4n 0x680 full-slot bind.
bool VkGx_XfUploadOptEnabled();

// A5o: SCR_A5O_VULKAN_SHADER_PIPE_OPT=1 — single key-hash, sticky in-CB module/pipeline reuse.
// Default off.
bool VkGx_ShaderPipeOptEnabled();

// A5o: SCR_A5O_VULKAN_GEOMETRY_COPY_OPT=1 — word-oriented VB/IB ring copies for large payloads.
// Default off.
bool VkGx_GeomCopyOptEnabled();

// A5p: SCR_A5P_VULKAN_SHADER_LOOKUP_OPT=1 — last-key memcmp (skip hash) + 4-slot last-hash
// module/pipeline fast path before unordered_map. Default off. Falls back to A5o/base.
bool VkGx_ShaderLookupOptEnabled();

// A5p: SCR_A5P_VULKAN_PIPELINE_CACHE_OPT=1 — persistent VkPipelineCache under
// UserDir/shadercache_vk/pipeline_cache.bin with device UUID validation. Default off.
bool VkGx_PipelineCacheOptEnabled();

// Rate-limited diagnostic for ops not yet on Vulkan.
void VkGx_NoteUnsupported(const char* op);
