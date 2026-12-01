#pragma once
// A7a–A7l — Host-native rendering contract at the GX→Vulkan boundary.
//
// Staging object: GfxDrawBatch (see gfx_draw.h) — filled by GX Flush, sealed
// by NativeRender_SealDrawBatch. Authoritative Vulkan draw contract:
// NativeDrawPacket (A7l), assembled after A7a–A7k seals.
// Clear / EFB / XFB enter Vulkan through Native*Request facades (A7e).
// Compatibility front-end translates guest GX into sealed host requests.
// Vulkan consumes only packets / Native*Request — never GX FIFO bytes, PPC
// structures, or mutable g_gx / live BP/CP/XF during draw recording.
//
// Ownership after NativeRender_SealDrawBatch / SubmitDraw:
//   - verts / indices (A7b): host ping-pong geom arenas.
//   - tex[] (A7c): shared host pixel cache + sealed sampler values.
//   - xfmem (A7a): host XF snapshot.
//   - vsKey / psKey (A7d): canonical host shader-identity cache (shared by exact
//     memcmp equality; hash is lookup accelerator only).
//   - vs / ps constants + blend/depth/cull/viewport (A7d): per-draw host snapshot
//     (ping-pong); independent when two draws share a shader identity.
//
// A7e operation facades:
//   - NativeClearRequest / NativeRender_Clear
//   - NativeEfbCopyRequest / NativeRender_CopyEfb
//   - NativeXfbPresentRequest / NativeRender_PresentXfb
//   Requests are value-sealed before VkGx execution. No guest VAs in the public
//   contract. XFB present blits the host EFB attachment (not guest XFB RAM).
//
// Sync submission / fences / queue behaviour are unchanged by A7a–A7e.
#include "gfx_draw.h"
#include "render/native_render_target.h"
#include "render/native_resource_layout.h"
#include "render/native_resource_lifetime.h"
#include "render/native_texture.h"

#include <cstdint>
#include <string>

struct NativeRenderStats
{
    uint64_t drawsSubmitted = 0;
    uint64_t xfSeals = 0;
    uint64_t xfSealBytes = 0;
    uint64_t xfAlreadySealed = 0;
    uint64_t drawFails = 0;

    uint64_t geomSeals = 0;
    uint64_t vertSealBytes = 0;
    uint64_t indexSealBytes = 0;
    uint64_t geomAlreadySealed = 0;
    uint64_t geomSealFails = 0;
    uint64_t geomEmpty = 0;

    uint64_t texMapsSealed = 0;
    uint64_t texPixelSeals = 0;
    uint64_t texSealShared = 0;
    uint64_t texSealBytes = 0;
    uint64_t texIdentityOnly = 0;
    uint64_t texEfbSealed = 0;
    uint64_t texAlreadySealed = 0;
    uint64_t texSealFails = 0;
    uint64_t sampSealed = 0;
    uint64_t texCacheEntries = 0;

    // A7n: decode-into-host-cache + native upload descriptions
    uint64_t texDecodePrepare = 0;
    uint64_t texDecodeHit = 0;      // host pixel cache hit (skip re-decode)
    uint64_t texDecodeMiss = 0;     // allocated writable host mips for boundary decode
    uint64_t texDecodeFinish = 0;
    uint64_t texDecodeFail = 0;
    uint64_t texUploadNative = 0;   // seals that published NativeTexture::Upload
    uint64_t texDirectDecodeBytes = 0; // host bytes allocated for direct decode (no scratch copy)

    // A7d material / shader-key seal
    uint64_t matSeals = 0;          // successful material seals
    uint64_t matSealShared = 0;     // reused existing shader identity
    uint64_t matSealBytes = 0;      // bytes copied into identity + param slots
    uint64_t matAlreadySealed = 0;
    uint64_t matSealFails = 0;
    uint64_t matEmpty = 0;          // no shader keys needed (empty geom)
    uint64_t shaderIdentities = 0;  // unique canonical VSKey+PSKey entries

    // A7o: native shader parameter seals / GPU layout
    uint64_t paramSeals = 0;
    uint64_t paramSealBytes = 0;
    uint64_t paramSerialize = 0; // counted when packet carries params (seal path)

    // A7p: resource layout + bindings
    uint64_t resLayouts = 0;
    uint64_t resBinds = 0;
    uint64_t resBindFails = 0;

    // A7q: packet retain tables
    uint64_t resRetains = 0;
    uint64_t resRetainFails = 0;

    // A7r: ordered frame command stream
    uint64_t frameCmds = 0;
    uint64_t frameEnds = 0;
    uint64_t frameRecordFails = 0;
    uint64_t frameExecFails = 0;

    // A7s: native render targets
    uint64_t rtSeals = 0;
    uint64_t rtSealFails = 0;
    uint64_t rtPacketTargets = 0;
    uint64_t rtClearTargets = 0;
    uint64_t rtEfbTargets = 0;

    // A7f native shader IR
    uint64_t shaderIrTranslations = 0;
    uint64_t shaderIrInternHits = 0;
    uint64_t shaderIrInternMisses = 0;
    uint64_t shaderIrUnique = 0;
    uint64_t shaderIrFails = 0;

    // A7g native vertex layout
    uint64_t vertLayoutTranslations = 0;
    uint64_t vertLayoutInternHits = 0;
    uint64_t vertLayoutInternMisses = 0;
    uint64_t vertLayoutUnique = 0;
    uint64_t vertLayoutFails = 0;
    uint64_t vertLayoutMatchFails = 0;

    // A7h packed vertex stream (HostVertex → pack); A7i direct path uses vertDirect*
    uint64_t vertPacks = 0;
    uint64_t vertPackFails = 0;
    uint64_t vertPackBytesIn = 0;
    uint64_t vertPackBytesOut = 0;

    // A7i: GX → packed decode directly into the pending A7b write slot
    uint64_t vertDirectAppends = 0;
    uint64_t vertDirectVerts = 0;
    uint64_t vertDirectBytes = 0;
    uint64_t vertDirectSeals = 0;
    uint64_t vertDirectAbandons = 0;
    uint64_t vertDirectFails = 0;
    uint64_t vertHostVertexBytesAvoided = 0; // vertCount * sizeof(HostVertex) on direct seals

    // A7j: native draw command + index validation
    uint64_t drawCmdSeals = 0;
    uint64_t drawCmdSealFails = 0;
    uint64_t drawCmdAlreadySealed = 0;
    uint64_t drawCmdUnique = 0;
    uint64_t indexValidations = 0;
    uint64_t indexValidationFails = 0;
    uint64_t indexBytesSealed = 0;
    uint64_t indexedDraws = 0;
    uint64_t topoTri = 0;
    uint64_t topoLine = 0;
    uint64_t topoPoint = 0;

    // A7k: native graphics pipeline identity
    uint64_t pipeSeals = 0;
    uint64_t pipeSealFails = 0;
    uint64_t pipeAlreadySealed = 0;
    uint64_t pipeUnique = 0;
    uint64_t pipeInternHits = 0;
    uint64_t pipeInternMisses = 0;

    // A7l: complete native draw packet
    uint64_t packetSeals = 0;
    uint64_t packetFails = 0;
    uint64_t packetEmpty = 0;
    uint64_t packetSubmits = 0;
    uint64_t packetSealNs = 0; // CPU ns assembling packet after A7a–A7k seals

    // A7e clear / EFB / XFB facades
    uint64_t clearSeals = 0;
    uint64_t clearExecs = 0;
    uint64_t clearFails = 0;
    uint64_t efbSeals = 0;
    uint64_t efbExecs = 0;
    uint64_t efbFails = 0;
    uint64_t efbBytes = 0; // approximate dest region bytes (w*h*4 host estimate)
    uint64_t xfbSeals = 0;
    uint64_t xfbExecs = 0;
    uint64_t xfbFails = 0;
};

const NativeRenderStats& NativeRender_Stats();
void NativeRender_ResetStats();

bool NativeRender_SealDrawBatch(GfxDrawBatch& batch);

// A7i — reserve packed vertex bytes in the pending A7b write slot (before Seal).
// Decode into the returned pointer; SealGeom adopts the reservation (no HostVertex pack).
// Returns nullptr on overflow / mismatch / alloc failure (pending slot left unchanged on fail
// after the first successful append of a batch — caller must Abandon on decode failure).
uint8_t* NativeRender_GeomAppendPacked(uint32_t vertCount, uint32_t stride,
                                       const NativeVertex::Layout* layout);
void NativeRender_GeomAbandonPending();
bool NativeRender_GeomPendingActive();
uint32_t NativeRender_GeomPendingVertCount();
const NativeVertex::Layout* NativeRender_GeomPendingLayout();
const uint8_t* NativeRender_GeomPendingVerts();

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch);
bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch);
bool NativeRender_TexIsSealed(const GfxDrawBatch& batch);

// A7n — prepare host-owned mip storage for GX→RGBA8 decode at the compatibility boundary.
// On hit: mip[] point at immutable cached pixels; do not write; upload may be non-null.
// On miss: mip[] are writable uninitialized host buffers sized to mipW/mipH; caller must
// DecodeLevelRgba8 into them then NativeRender_FinishTexDecode.
struct NativeTexDecodeTarget
{
    bool hit = false;
    uint32_t levels = 0;
    uint32_t* mip[16]{};
    uint32_t mipW[16]{};
    uint32_t mipH[16]{};
    const NativeTexture::Upload* upload = nullptr;
};

bool NativeRender_PrepareTexDecode(uint64_t key, uint64_t contentHash, uint32_t w, uint32_t h,
                                   uint32_t levels, bool isIndexed, NativeTexDecodeTarget& out);
bool NativeRender_FinishTexDecode(uint64_t key, uint64_t contentHash,
                                  NativeTexture::Upload& outUpload);
void NativeRender_AbandonTexDecode(uint64_t key, uint64_t contentHash);

bool NativeRender_MaterialIsSealed(const GfxDrawBatch& batch);
bool NativeRender_DrawCommandIsSealed(const GfxDrawBatch& batch);
bool NativeRender_PipelineIsSealed(const GfxDrawBatch& batch);

// Hash accelerator for shader keys (not a proof of equality — use memcmp / ==).
uint64_t NativeRender_HashShaderKeys(const VSKey& vs, const PSKey& ps);

// ---------------------------------------------------------------------------
// A7l — Complete immutable native draw packet (aggregate of A7a–A7k)
// ---------------------------------------------------------------------------
// Assembled once after SealDrawBatch. Holds value snapshots + references to
// already host-owned arenas / interned IR. No Vk* handles, no guest VAs, no
// pointers into mutable g_gx. Lifetime of referenced arenas matches Sync
// submission (packet is consumed before the next Seal overwrites its slot).
struct NativeDrawPacket
{
    uint8_t schemaVersion = 1;
    uint8_t sealed = 0; // 1 after successful Assemble
    uint8_t hasShaderKeys = 0;
    uint8_t xfDirty = 1;
    uint8_t _pad0[4]{};

    // Geometry (A7b/A7h/A7i) — host arena slices
    const void* verts = nullptr;
    const uint32_t* indices = nullptr;
    uint32_t vertCount = 0;
    uint32_t vertStride = 0;
    uint32_t indexCount = 0;

    const NativeVertex::Layout* layout = nullptr;
    const NativeDraw::Command* draw = nullptr;
    const NativePipeline::Description* pipeline = nullptr;
    const NativeShader::Program* shader = nullptr;

    // XF (A7a) — host snapshot
    const float* xfmem = nullptr;
    uint32_t xfFloatCount = 0;
    uint32_t xfDirtyBegin = 0;
    uint32_t xfDirtyEnd = 0;
    uint64_t xfGeneration = 0;

    // Material params (A7o) — native shader parameters (Vulkan execution representation).
    // Legacy VSConstants/PSConstants are not retained on the packet.
    NativeShader::Parameters shaderParams{};
    uint8_t hasShaderParams = 0;
    VSKey vsKey{};
    PSKey psKey{};

    // Textures / samplers (A7c) — host pixel refs + sealed sampler values
    GfxTexBind tex[8]{};
    uint32_t usedMaps = 0;

    // A7p: shader resource requirements + resolved host bindings (no Vk*, no GX)
    const NativeResource::Layout* resourceLayout = nullptr;
    NativeResource::Bindings resourceBindings{};

    // A7q: explicit CPU retain table (identities + generations; no Vk*)
    NativeLifetime::RetainTable resourceRetains{};

    // A7s: exact colour/depth attachments for this draw (immutable after seal)
    const NativeRenderTarget::Target* renderTarget = nullptr;

    // Dynamic draw state (not pipeline identity)
    GfxViewport viewport{};
    GfxScissor scissor{};
};

// Build packet from a fully sealed GfxDrawBatch. Does not deep-copy geometry /
// textures / IR — reuses sealed pointers. Fails atomically (out.sealed stays 0).
bool NativeRender_AssembleDrawPacket(const GfxDrawBatch& sealedBatch, NativeDrawPacket& out);
bool NativeRender_DrawPacketIsComplete(const NativeDrawPacket& packet);
const NativeDrawPacket& NativeRender_LastDrawPacket();

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error);

// ---------------------------------------------------------------------------
// A7e — Clear / EFB / XFB host operation requests (no GX types, no guest VAs)
// ---------------------------------------------------------------------------

struct NativeClearRequest
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0; // GX pixel rect (inclusive-exclusive)
    float color[4]{0, 0, 0, 1};         // RGBA
    float depth = 1.0f;
    bool clearColor = false;
    bool clearDepth = false;
    // Stencil clear is unused by current GX PE path; reserved for completeness.
    bool clearStencil = false;
    uint32_t stencil = 0;
    // A7s: sealed attachments being cleared (required after SealClear).
    const NativeRenderTarget::Target* target = nullptr;
};

// Opaque destKey: host cache identity derived at the compatibility boundary
// (historically guest EA bits). Vulkan must not treat it as a dereferenceable VA.
struct NativeEfbCopyRequest
{
    int sx = 0, sy = 0, sw = 0, sh = 0;
    uint32_t destKey = 0;
    uint32_t fmt = 0;
    bool intensity = false;
    bool depthSrc = false;
    bool half = false;
    uint32_t gxFrame = ~0u;
    // Fingerprint of guest dest RAM captured at the boundary (optional but preferred).
    uint64_t ramHash = 0;
    uint32_t ramSize = 0;
    bool hasRamFingerprint = false;
    // A7s: sealed source EFB target (required after SealEfbCopy). Dest remains destKey.
    const NativeRenderTarget::Target* sourceTarget = nullptr;
};

// A7m: host-native EFB-copy cache lookup identity. Guest RAM is fingerprinted at the
// GX compatibility boundary; Vulkan compares sealed values only (never PhysPtr).
struct NativeEfbCopyLookup
{
    uint32_t destKey = 0;       // opaque cache key (historically guest EA bits)
    uint32_t gxFrame = ~0u;     // ~0u ⇒ skip freshness (post-decision bind path)
    uint64_t ramHash = 0;       // current dest-RAM fingerprint (boundary)
    uint32_t ramSize = 0;       // bytes covered by ramHash
    bool hasRamFingerprint = false;
};

// Cross-frame freshness: same-frame always hits; cross-frame requires matching sealed
// fingerprint. entrySize==0 means the cache entry has no stored fingerprint → miss.
inline bool NativeEfb_FreshnessHit(const NativeEfbCopyLookup& look, uint32_t entryHashedFrame,
                                   uint64_t entryRamHash, uint32_t entryRamSize)
{
    if (look.gxFrame == ~0u) return true;
    if (look.gxFrame == entryHashedFrame) return true;
    if (entryRamSize == 0) return false;
    if (!look.hasRamFingerprint || look.ramSize != entryRamSize) return false;
    return look.ramHash == entryRamHash;
}

// XFB presentation: blit host EFB region → swapchain. Guest VI/XFB timing stays above.
struct NativeXfbPresentRequest
{
    int sx = 0, sy = 0, sw = 0, sh = 0; // EFB source rect in GX pixels
};

// Seal into host-owned last-request slots (value copy). Returns false on invalid.
bool NativeRender_SealClear(const NativeClearRequest& in, NativeClearRequest& out);
bool NativeRender_SealEfbCopy(const NativeEfbCopyRequest& in, NativeEfbCopyRequest& out);
bool NativeRender_SealXfbPresent(const NativeXfbPresentRequest& in, NativeXfbPresentRequest& out);

const NativeClearRequest& NativeRender_LastClear();
const NativeEfbCopyRequest& NativeRender_LastEfbCopy();
const NativeXfbPresentRequest& NativeRender_LastXfbPresent();

// Seal + execute through VkGx (inactive backend → seal-only success).
bool NativeRender_Clear(const NativeClearRequest& req, std::string& error);
bool NativeRender_CopyEfb(const NativeEfbCopyRequest& req, std::string& error);
bool NativeRender_PresentXfb(const NativeXfbPresentRequest& req, std::string& error);
