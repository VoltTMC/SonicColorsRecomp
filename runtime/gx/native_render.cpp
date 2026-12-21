#include "native_render.h"
#include "../render/native_draw.h"
#include "../render/native_frame.h"
#include "../render/native_pipeline.h"
#include "../render/native_resource_layout.h"
#include "../render/native_shader_ir.h"
#include "../render/native_shader_parameters.h"
#include "../render/native_texture.h"
#include "../render/native_vertex_layout.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <unordered_map>
#include <vector>

bool VkGx_IsActive();
bool VkGx_DrawPacket(const NativeDrawPacket& packet, std::string& error);
bool VkGx_DrawIndexedImmediate(const NativeDrawPacket& packet, std::string& error);
bool GfxNative_ImmediateFlushEnabled();
void GfxNative_NoteA181ImmediateHit();
void GfxNative_NoteA181ImmediateMiss();
bool GfxNative_PipeThinRefreshEnabled();
void GfxNative_NoteA183PipeThinRefresh();
bool GfxNative_GxImmediateEnabled();
void GfxNative_NoteA187LiveDraw();
bool VkGx_ClearEfb(int x0, int y0, int x1, int y1, float r, float g, float b, float a, float depth,
                   bool clearColor, bool clearDepth, std::string& error);
bool VkGx_PresentXfb(int sx, int sy, int sw, int sh, std::string& error);
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest& req, std::string& error);

namespace
{
NativeRenderStats s_stats{};

alignas(16) float s_xfSnap[0x1000]{};
// A109: last memcpy source + renderer xfGeneration captured into s_xfSnap.
// Packets borrow s_xfSnap (A7r Sync); deferring Execute across a later SealXf is unsafe.
const float* s_xfSnapSrc = nullptr;
uint64_t s_xfSnapGen = 0;
bool s_xfSnapValid = false;
int s_xfSealReuse = -1; // SCR_A109_XF_SEAL_REUSE (default on)
int s_xfSealPartial = -1; // A160 SCR_A160_NESTED_FLUSH_OPT — dirty-range SealXf
int s_matSealReuse = -1; // SCR_A110_MAT_SEAL_REUSE (default on)
int s_pipeSealReuse = -1; // SCR_A111_PIPE_SEAL_REUSE (default on)
int s_matMissReuse = -1; // SCR_A112_MAT_MISS_REUSE (default on)
int s_asmReuse = -1;     // SCR_A113_ASM_REUSE (default on)
int s_matSlotFast = -1;  // SCR_A114_MAT_SLOT_FAST (default on)
int s_sealOpt = -1;      // SCR_A115_SEAL_OPT (default on)
int s_packetCopyOpt = -1; // SCR_A117_PACKET_COPY_OPT (default on)
int s_matSealOpt = -1;    // SCR_A118_MATERIAL_SEAL_OPT (default on)
int s_thinFlush = -1;     // SCR_A162_THIN_FLUSH (default on)
int s_directDrawPacket = -1; // A169 SCR_A169_DIRECT_DRAW_PACKET (default on)
// A167: last successful SubmitDraw mat/pipe/tex gens (thin may reuse sealed resources).
bool s_thinIdValid = false;
uint64_t s_thinIdMatGen = 0;
uint64_t s_thinIdPipeGen = 0;
uint64_t s_thinIdTexGen = 0;

bool XfSealReuseEnabled()
{
    if (s_xfSealReuse < 0)
    {
        const char* e = std::getenv("SCR_A109_XF_SEAL_REUSE");
        s_xfSealReuse = (e && e[0] == '0') ? 0 : 1;
    }
    return s_xfSealReuse != 0;
}

bool XfSealPartialEnabled()
{
    if (s_xfSealPartial < 0)
    {
        // Same master flag as Flush prep sticky (SCR_A160_NESTED_FLUSH_OPT).
        const char* e = std::getenv("SCR_A160_NESTED_FLUSH_OPT");
        s_xfSealPartial = (e && e[0] == '0') ? 0 : 1;
    }
    return s_xfSealPartial != 0;
}

bool MatSealReuseEnabled()
{
    if (s_matSealReuse < 0)
    {
        const char* e = std::getenv("SCR_A110_MAT_SEAL_REUSE");
        s_matSealReuse = (e && e[0] == '0') ? 0 : 1;
    }
    return s_matSealReuse != 0;
}

bool PipeSealReuseEnabled()
{
    if (s_pipeSealReuse < 0)
    {
        const char* e = std::getenv("SCR_A111_PIPE_SEAL_REUSE");
        s_pipeSealReuse = (e && e[0] == '0') ? 0 : 1;
    }
    return s_pipeSealReuse != 0;
}

bool MatMissReuseEnabled()
{
    if (s_matMissReuse < 0)
    {
        const char* e = std::getenv("SCR_A112_MAT_MISS_REUSE");
        s_matMissReuse = (e && e[0] == '0') ? 0 : 1;
    }
    return s_matMissReuse != 0;
}

bool AsmReuseEnabled()
{
    if (s_asmReuse < 0)
    {
        const char* e = std::getenv("SCR_A113_ASM_REUSE");
        s_asmReuse = (e && e[0] == '0') ? 0 : 1;
    }
    return s_asmReuse != 0;
}

bool MatSlotFastEnabled()
{
    if (s_matSlotFast < 0)
    {
        const char* e = std::getenv("SCR_A114_MAT_SLOT_FAST");
        s_matSlotFast = (e && e[0] == '0') ? 0 : 1;
    }
    return s_matSlotFast != 0;
}

bool SealOptEnabled()
{
    if (s_sealOpt < 0)
    {
        const char* e = std::getenv("SCR_A115_SEAL_OPT");
        s_sealOpt = (e && e[0] == '0') ? 0 : 1;
    }
    return s_sealOpt != 0;
}

bool PacketCopyOptEnabled()
{
    if (s_packetCopyOpt < 0)
    {
        const char* e = std::getenv("SCR_A117_PACKET_COPY_OPT");
        s_packetCopyOpt = (e && e[0] == '0') ? 0 : 1;
    }
    return s_packetCopyOpt != 0;
}

bool MatSealOptEnabled()
{
    if (s_matSealOpt < 0)
    {
        const char* e = std::getenv("SCR_A118_MATERIAL_SEAL_OPT");
        s_matSealOpt = (e && e[0] == '0') ? 0 : 1;
    }
    return s_matSealOpt != 0;
}

bool ThinFlushEnabled()
{
    if (s_thinFlush < 0)
    {
        const char* e = std::getenv("SCR_A162_THIN_FLUSH");
        s_thinFlush = (e && e[0] == '0') ? 0 : 1;
    }
    return s_thinFlush != 0;
}

bool DirectDrawPacketEnabled()
{
    if (s_directDrawPacket < 0)
    {
        const char* e = std::getenv("SCR_A169_DIRECT_DRAW_PACKET");
        s_directDrawPacket = (e && e[0] == '0') ? 0 : 1;
        // Logged via A169-present; avoid pulling logger into this TU's hot path.
    }
    return s_directDrawPacket != 0;
}
} // namespace — reopen below for export

bool NativeRender_DirectDrawPacketEnabled() { return DirectDrawPacketEnabled(); }

namespace
{

// A162: usedMaps + tex key/contentHash identity (sticky Flush already validated cache).
bool ThinTexKeyMatches(const NativeDrawPacket& pkt, const GfxDrawBatch& batch)
{
    if (pkt.usedMaps != batch.usedMaps) return false;
    for (int i = 0; i < 8; i++)
    {
        if (!(batch.usedMaps & (1u << i))) continue;
        if (pkt.tex[i].use != batch.tex[i].use || pkt.tex[i].key != batch.tex[i].key ||
            pkt.tex[i].contentHash != batch.tex[i].contentHash)
            return false;
    }
    return true;
}

// A117: cheap tex identity for LastDrawPacket payload skip (not full GfxTexBind memcmp).
bool TexPayloadMatches(const GfxTexBind dst[8], const GfxTexBind src[8], uint32_t usedMaps)
{
    for (int i = 0; i < 8; i++)
    {
        const bool care = (usedMaps & (1u << i)) != 0 || src[i].use || dst[i].use;
        if (!care) continue;
        const GfxTexBind& a = dst[i];
        const GfxTexBind& b = src[i];
        if (a.use != b.use || a.key != b.key || a.contentHash != b.contentHash || a.rgba != b.rgba ||
            a.nativeUpload != b.nativeUpload || a.w != b.w || a.h != b.h || a.levels != b.levels ||
            a.wrapU != b.wrapU || a.wrapV != b.wrapV || a.magLinear != b.magLinear ||
            a.minLinear != b.minLinear || a.mipFilter != b.mipFilter ||
            a.efbCopyAddr != b.efbCopyAddr || a.minLod != b.minLod || a.maxLod != b.maxLod)
            return false;
        const uint32_t levels = b.levels ? b.levels : 1u;
        for (uint32_t l = 0; l < levels && l < 16u; l++)
        {
            if (a.mipRgba[l] != b.mipRgba[l] || a.mipW[l] != b.mipW[l] || a.mipH[l] != b.mipH[l])
                return false;
        }
    }
    return true;
}

// A111: last interned Description + complete identity inputs (not BP generation alone).
struct StickyPipeSeal
{
    bool valid = false;
    NativePipeline::StateSnapshot snap{};
    const NativeShader::Program* shader = nullptr;
    uint64_t shaderHash = 0;
    uint64_t layoutHash = 0;
    const NativeVertex::Layout* layout = nullptr;
    NativeDraw::Topology topology = NativeDraw::Topology::TriangleList;
    NativeRenderTarget::ColorFormat colorFormat = NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm;
    NativeRenderTarget::DepthFormat depthFormat = NativeRenderTarget::DepthFormat::D32_Sfloat;
    uint8_t sampleCount = 1;
    const NativePipeline::Description* desc = nullptr;
};
StickyPipeSeal s_stickyPipe{};

// A113: sticky AssembleDrawPacket pieces that are pure functions of sealed inputs.
// Bindings are intentionally not sticky — GfxTexBind[8] memcmp (~2.6 KiB) exceeded
// BuildBindings cost on TR1; layout (Program*) and primary RT remain high-value.
struct StickyAsm
{
    const NativeShader::Program* shader = nullptr;
    const NativeResource::Layout* resourceLayout = nullptr;

    const NativeRenderTarget::Target* renderTarget = nullptr;
    uint64_t primaryGen = 0;
    const NativePipeline::Description* pipeline = nullptr;
};
StickyAsm s_stickyAsm{};

uint64_t MonoNsPacket()
{
    using clock = std::chrono::steady_clock;
    return (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now().time_since_epoch())
        .count();
}

struct GeomSlot
{
    std::vector<uint8_t> vertBytes; // A7h packed stream (layout.stride * vertCount)
    std::vector<uint32_t> indices;
    // A115: indices produced by ExpandGxPrimitive (in-range by construction).
    bool indicesTrusted = false;
};
GeomSlot s_geom[2]{};
unsigned s_geomWrite = 0;
constexpr uint64_t kMaxGeomBytes = 64ull * 1024ull * 1024ull;

// A115: sticky NativeDraw::Command when topology/counts/stride/layout match.
struct StickyDrawCmd
{
    bool valid = false;
    NativeDraw::Topology topology = NativeDraw::Topology::TriangleList;
    uint32_t indexCount = 0;
    uint32_t vertCount = 0;
    uint32_t stride = 0;
    const NativeVertex::Layout* layout = nullptr;
    const NativeDraw::Command* cmd = nullptr;
};
StickyDrawCmd s_stickyDraw{};

// A7i: pending packed decode into the next write slot (before SealGeom commits).
struct GeomPending
{
    bool active = false;
    unsigned slot = 0;
    uint32_t stride = 0;
    uint32_t vertCount = 0;
    const NativeVertex::Layout* layout = nullptr;
};
GeomPending s_geomPending{};

// A7c/A7n: shared immutable host RGBA keyed by texture identity + content hash.
struct HostTexPixels
{
    uint64_t key = 0;
    uint64_t contentHash = 0;
    uint32_t levels = 1;
    uint32_t mipW[16]{};
    uint32_t mipH[16]{};
    std::vector<uint32_t> mip[16];
    uint64_t lastGen = 0;
    uint8_t isIndexed = 0;
    uint8_t ready = 0; // 1 after FinishTexDecode or SealTex copy-in
    NativeTexture::Upload upload{};
};

void RebuildUpload(HostTexPixels& e)
{
    NativeTexture::Upload u{};
    u.schemaVersion = 1;
    u.format = NativeTexture::HostPixelFormat::Rgba8Unorm;
    u.levels = e.levels;
    u.id.imageKey = e.key;
    u.id.contentHash = e.contentHash;
    u.id.width = e.mipW[0];
    u.id.height = e.mipH[0];
    u.id.levels = e.levels;
    u.id.isIndexed = e.isIndexed;
    for (uint32_t lv = 0; lv < e.levels && lv < 16u; lv++)
        u.level[lv] = NativeTexture::MakeRgba8Level(e.mipW[lv], e.mipH[lv], e.mip[lv].data());
    e.upload = u;
    e.ready = 1;
}

std::unordered_map<uint64_t, std::unique_ptr<HostTexPixels>> s_texPixels;
uint64_t s_texSealGen = 0;
constexpr uint64_t kMaxTexEntryBytes = 64ull * 1024ull * 1024ull;
constexpr size_t kMaxTexEntries = 512;

struct TexSealSlot
{
    GfxTexBind binds[8]{};
};
TexSealSlot s_texSlots[2]{};
unsigned s_texWrite = 0;

uint64_t MixTexId(uint64_t key, uint64_t contentHash)
{
    return key ^ (contentHash * 0x9E3779B97F4A7C15ull);
}

bool PtrInHostTex(const uint32_t* p)
{
    if (!p) return false;
    for (auto& kv : s_texPixels)
    {
        HostTexPixels* e = kv.second.get();
        if (!e) continue;
        for (uint32_t lv = 0; lv < e->levels && lv < 16; lv++)
        {
            if (!e->mip[lv].empty() && p >= e->mip[lv].data() &&
                p < e->mip[lv].data() + e->mip[lv].size())
                return true;
        }
    }
    return false;
}

bool MapIsSealed(const GfxTexBind& t)
{
    if (!t.use) return true;
    if (t.efbCopyAddr)
        return t.rgba == nullptr && t.nativeUpload == nullptr; // EFB identity path
    if (!t.rgba)
        return t.nativeUpload == nullptr; // Vulkan tex-cache hit / identity-only
    // A7n: host pixels from PrepareTexDecode are not sealed until Upload is attached.
    return PtrInHostTex(t.rgba) && t.nativeUpload != nullptr;
}

bool GeomPointsAtSlot(const GfxDrawBatch& batch, unsigned i)
{
    const GeomSlot& s = s_geom[i];
    if (batch.vertCount == 0 && batch.indexCount == 0)
        return batch.verts == nullptr && batch.indices == nullptr;
    if (batch.vertCount > 0)
    {
        const uint32_t stride = batch.vertStride ? batch.vertStride
                                                 : (batch.nativeVertexLayout ? batch.nativeVertexLayout->stride : 0);
        if (!stride || s.vertBytes.size() != (size_t)stride * batch.vertCount) return false;
        if (batch.verts != s.vertBytes.data()) return false;
    }
    else if (batch.verts != nullptr)
        return false;
    if (batch.indexCount > 0)
    {
        if (s.indices.size() != batch.indexCount) return false;
        if (batch.indices != s.indices.data()) return false;
    }
    else if (batch.indices != nullptr)
        return false;
    return true;
}

void ClearGeomPointers(GfxDrawBatch& batch)
{
    batch.verts = nullptr;
    batch.vertCount = 0;
    batch.vertStride = 0;
    batch.indices = nullptr;
    batch.indexCount = 0;
    batch.nativeVertexLayout = nullptr;
    batch.nativeDraw = nullptr;
    batch.nativePipeline = nullptr;
}

} // namespace (pause for A7i exports — resumed below)

void NativeRender_GeomAbandonPending()
{
    if (!s_geomPending.active) return;
    s_geom[s_geomPending.slot].vertBytes.clear();
    s_geomPending = {};
    s_stats.vertDirectAbandons++;
}

bool NativeRender_GeomPendingActive() { return s_geomPending.active; }

uint32_t NativeRender_GeomPendingVertCount() { return s_geomPending.vertCount; }

const NativeVertex::Layout* NativeRender_GeomPendingLayout() { return s_geomPending.layout; }

const uint8_t* NativeRender_GeomPendingVerts()
{
    if (!s_geomPending.active) return nullptr;
    return s_geom[s_geomPending.slot].vertBytes.data();
}

uint8_t* NativeRender_GeomAppendPacked(uint32_t vertCount, uint32_t stride,
                                       const NativeVertex::Layout* layout)
{
    if (!layout || stride == 0 || stride != layout->stride || layout->schemaVersion != 2 ||
        vertCount == 0)
    {
        s_stats.vertDirectFails++;
        return nullptr;
    }
    const uint64_t addBytes = (uint64_t)vertCount * (uint64_t)stride;
    if (addBytes / stride != vertCount || addBytes > kMaxGeomBytes)
    {
        s_stats.vertDirectFails++;
        return nullptr;
    }

    if (!s_geomPending.active)
    {
        s_geomPending.active = true;
        s_geomPending.slot = s_geomWrite % 2u;
        s_geomPending.stride = stride;
        s_geomPending.vertCount = 0;
        s_geomPending.layout = layout;
        s_geom[s_geomPending.slot].vertBytes.clear();
        s_geom[s_geomPending.slot].indices.clear();
    }
    else if (s_geomPending.stride != stride || s_geomPending.layout != layout ||
             s_geomPending.slot != (s_geomWrite % 2u))
    {
        s_stats.vertDirectFails++;
        return nullptr;
    }

    const uint64_t newCount = (uint64_t)s_geomPending.vertCount + vertCount;
    const uint64_t newBytes = newCount * stride;
    if (newCount > 0xFFFFFFFFu || newBytes / stride != newCount || newBytes > kMaxGeomBytes)
    {
        s_stats.vertDirectFails++;
        return nullptr;
    }

    GeomSlot& dst = s_geom[s_geomPending.slot];
    const size_t oldBytes = dst.vertBytes.size();
    try
    {
        dst.vertBytes.resize((size_t)newBytes);
    }
    catch (const std::bad_alloc&)
    {
        s_stats.vertDirectFails++;
        dst.vertBytes.resize(oldBytes);
        return nullptr;
    }

    uint8_t* out = dst.vertBytes.data() + oldBytes;
    s_geomPending.vertCount = (uint32_t)newCount;
    s_stats.vertDirectAppends++;
    s_stats.vertDirectVerts += vertCount;
    s_stats.vertDirectBytes += addBytes;
    return out;
}

namespace
{
bool SealXf(GfxDrawBatch& batch)
{
    if (!batch.xfmem || batch.xfFloatCount == 0)
        return true;
    const uint32_t n = std::min(batch.xfFloatCount, (uint32_t)(sizeof(s_xfSnap) / sizeof(s_xfSnap[0])));
    if (batch.xfmem == s_xfSnap && !batch.xfDirty)
    {
        s_stats.xfAlreadySealed++;
        return true;
    }
    // A109: Imm XF barriers often re-flush pending geometry under the same XF generation.
    // batch.xfmem is rebound to NativeTransform::FloatMem()/guest each Flush, so the
    // already-sealed pointer check misses; skip memcpy when snap already holds this gen.
    if (XfSealReuseEnabled() && s_xfSnapValid && batch.xfmem == s_xfSnapSrc &&
        batch.xfGeneration == s_xfSnapGen)
    {
        batch.xfmem = s_xfSnap;
        // A164: snap already holds this gen — clear dirty so DrawPacket can skip XF upload
        // when the GPU slot already recorded the same generation (Imm re-flush under same XF).
        batch.xfDirty = false;
        batch.xfDirtyBegin = 0;
        batch.xfDirtyEnd = 0;
        s_stats.xfSealReuse++;
        return true;
    }
    if (!s_xfSnapValid)
        s_stats.xfSealMissFirst++;
    else if (batch.xfmem != s_xfSnapSrc)
        s_stats.xfSealMissPtr++;
    else
        s_stats.xfSealMissGen++;
    const float* src = batch.xfmem;
    // A160: when snap already mirrors this XF source, copy only the dirty float range
    // (Vulkan DrawPacket already uploads partial ranges). Full copy when 0/0 or src change.
    const bool partialOk = XfSealPartialEnabled() && s_xfSnapValid && src == s_xfSnapSrc &&
                           batch.xfDirty && batch.xfDirtyEnd > batch.xfDirtyBegin &&
                           batch.xfDirtyEnd <= n;
    if (partialOk)
    {
        const uint32_t begin = batch.xfDirtyBegin;
        const uint32_t count = batch.xfDirtyEnd - begin;
        std::memcpy(s_xfSnap + begin, src + begin, (size_t)count * sizeof(float));
        s_xfSnapGen = batch.xfGeneration;
        batch.xfmem = s_xfSnap;
        s_stats.xfSeals++;
        s_stats.xfSealPartial++;
        s_stats.xfSealBytes += (uint64_t)count * sizeof(float);
        return true;
    }
    std::memcpy(s_xfSnap, src, (size_t)n * sizeof(float));
    s_xfSnapSrc = src;
    s_xfSnapGen = batch.xfGeneration;
    s_xfSnapValid = true;
    batch.xfmem = s_xfSnap;
    s_stats.xfSeals++;
    s_stats.xfSealBytes += (uint64_t)n * sizeof(float);
    return true;
}

bool SealGeom(GfxDrawBatch& batch)
{
    if (batch.indexCount == 0)
    {
        if (s_geomPending.active)
        {
            NativeRender_GeomAbandonPending();
        }
        ClearGeomPointers(batch);
        s_stats.geomEmpty++;
        return true;
    }
    if (!batch.indices || (batch.vertCount > 0 && !batch.verts))
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        return false;
    }
    if (NativeRender_GeomIsSealed(batch))
    {
        s_stats.geomAlreadySealed++;
        return true;
    }

    // A7i: verts already decoded into the pending write slot — seal indices only.
    const bool directPending =
        s_geomPending.active && batch.vertCount == s_geomPending.vertCount &&
        batch.vertStride == s_geomPending.stride && batch.nativeVertexLayout == s_geomPending.layout &&
        batch.verts == s_geom[s_geomPending.slot].vertBytes.data() &&
        s_geomPending.slot == (s_geomWrite % 2u);

    const bool sealOpt = SealOptEnabled();
    const NativeVertex::Layout* interned = nullptr;
    std::string err;
    if (sealOpt && batch.nativeVertexLayout)
    {
        // Flush / pending already interned this layout — skip FromHostComponents+Intern.
        interned = batch.nativeVertexLayout;
        s_stats.geomLayoutReuse++;
    }
    else
    {
        NativeVertex::Layout lay{};
        uint32_t mask = 0;
        if (batch.nativeVertexLayout)
            mask = batch.nativeVertexLayout->attribMask;
        else if (batch.hasShaderKeys)
            mask = batch.vsKey.components;
        if (!NativeVertex::FromHostComponents(mask, lay, &err))
        {
            s_stats.vertLayoutFails++;
            if (directPending) NativeRender_GeomAbandonPending();
            ClearGeomPointers(batch);
            return false;
        }
        const uint64_t beforeHits = NativeVertex::Stats().cacheHits;
        const uint64_t beforeMiss = NativeVertex::Stats().cacheMisses;
        interned = NativeVertex::Intern(lay);
        s_stats.vertLayoutTranslations++;
        if (NativeVertex::Stats().cacheHits > beforeHits)
            s_stats.vertLayoutInternHits++;
        if (NativeVertex::Stats().cacheMisses > beforeMiss)
            s_stats.vertLayoutInternMisses++;
        s_stats.vertLayoutUnique = NativeVertex::Stats().uniqueLayouts;
    }

    if (directPending && interned != s_geomPending.layout)
    {
        // Layout identity must match the reservation.
        s_stats.vertDirectFails++;
        s_stats.geomSealFails++;
        NativeRender_GeomAbandonPending();
        ClearGeomPointers(batch);
        return false;
    }

    const uint32_t stride = interned->stride;
    const uint64_t vbytes = (uint64_t)batch.vertCount * (uint64_t)stride;
    const uint64_t ibytes = (uint64_t)batch.indexCount * sizeof(uint32_t);
    if ((batch.vertCount > 0 && (stride == 0 || vbytes / stride != batch.vertCount)) ||
        ibytes / sizeof(uint32_t) != batch.indexCount || vbytes > kMaxGeomBytes ||
        ibytes > kMaxGeomBytes || vbytes + ibytes > kMaxGeomBytes)
    {
        s_stats.geomSealFails++;
        if (directPending) NativeRender_GeomAbandonPending();
        ClearGeomPointers(batch);
        return false;
    }

    const unsigned slot = s_geomWrite % 2u;
    GeomSlot& dst = s_geom[slot];

    if (directPending)
    {
        try
        {
            dst.indices.resize(batch.indexCount);
        }
        catch (const std::bad_alloc&)
        {
            s_stats.geomSealFails++;
            s_stats.vertDirectFails++;
            NativeRender_GeomAbandonPending();
            ClearGeomPointers(batch);
            return false;
        }
        std::memcpy(dst.indices.data(), batch.indices, (size_t)ibytes);
        // ExpandGxPrimitive indices are local 0..vertCount-1 (trusted for A115).
        dst.indicesTrusted = sealOpt;
        batch.nativeVertexLayout = interned;
        batch.verts = batch.vertCount ? dst.vertBytes.data() : nullptr;
        batch.vertStride = stride;
        batch.indices = dst.indices.data();
        s_geomPending = {};
        s_geomWrite++;
        s_stats.geomSeals++;
        s_stats.vertDirectSeals++;
        s_stats.vertSealBytes += vbytes;
        s_stats.indexSealBytes += ibytes;
        s_stats.vertPackBytesOut += vbytes;
        s_stats.vertHostVertexBytesAvoided += (uint64_t)batch.vertCount * sizeof(HostVertex);
        return true;
    }

    // A7h fallback: pack HostVertex scratch → arena (tests / non-direct callers).
    if (s_geomPending.active)
        NativeRender_GeomAbandonPending();

    try
    {
        dst.vertBytes.resize((size_t)vbytes);
        dst.indices.resize(batch.indexCount);
    }
    catch (const std::bad_alloc&)
    {
        s_stats.geomSealFails++;
        ClearGeomPointers(batch);
        dst.vertBytes.clear();
        dst.indices.clear();
        return false;
    }

    if (batch.vertCount)
    {
        const bool srcPacked =
            batch.vertStride == stride && batch.vertStride != 0 &&
            batch.vertStride != (uint32_t)sizeof(HostVertex);
        if (srcPacked)
        {
            std::memcpy(dst.vertBytes.data(), batch.verts, (size_t)vbytes);
            s_stats.vertPacks++;
            s_stats.vertPackBytesIn += vbytes;
            s_stats.vertPackBytesOut += vbytes;
            s_stats.vertHostVertexBytesAvoided += (uint64_t)batch.vertCount * sizeof(HostVertex);
        }
        else
        {
            const auto* src = static_cast<const HostVertex*>(batch.verts);
            if (!NativeVertex::PackFromHostVertices(*interned, src, batch.vertCount, dst.vertBytes.data(),
                                                    &err))
            {
                s_stats.vertPackFails++;
                s_stats.geomSealFails++;
                ClearGeomPointers(batch);
                dst.vertBytes.clear();
                dst.indices.clear();
                return false;
            }
            s_stats.vertPacks++;
            s_stats.vertPackBytesIn += (uint64_t)batch.vertCount * sizeof(HostVertex);
            s_stats.vertPackBytesOut += vbytes;
        }
    }
    std::memcpy(dst.indices.data(), batch.indices, (size_t)ibytes);
    dst.indicesTrusted = false; // HostVertex / non-ExpandGx callers — validate in SealDrawCommand
    batch.nativeVertexLayout = interned;
    batch.verts = batch.vertCount ? dst.vertBytes.data() : nullptr;
    batch.vertStride = stride;
    batch.indices = dst.indices.data();

    s_geomWrite++;
    s_stats.geomSeals++;
    s_stats.vertSealBytes += vbytes;
    s_stats.indexSealBytes += ibytes;
    return true;
}

bool TexPtrLiveInSlots(const uint32_t* p)
{
    if (!p) return false;
    for (unsigned s = 0; s < 2; s++)
    {
        for (int m = 0; m < 8; m++)
        {
            const GfxTexBind& t = s_texSlots[s].binds[m];
            if (t.rgba == p) return true;
            for (uint32_t lv = 0; lv < 16; lv++)
                if (t.mipRgba[lv] == p) return true;
        }
    }
    return false;
}

void PruneTexCache()
{
    if (s_texPixels.size() <= kMaxTexEntries) return;
    // Drop oldest unused entries (not referenced by either seal slot).
    std::vector<std::pair<uint64_t, uint64_t>> ages;
    ages.reserve(s_texPixels.size());
    for (auto& kv : s_texPixels)
        ages.push_back({kv.second->lastGen, kv.first});
    std::sort(ages.begin(), ages.end());
    for (auto& a : ages)
    {
        if (s_texPixels.size() <= kMaxTexEntries / 2) break;
        auto it = s_texPixels.find(a.second);
        if (it == s_texPixels.end()) continue;
        HostTexPixels* e = it->second.get();
        bool live = false;
        for (uint32_t lv = 0; lv < e->levels && lv < 16; lv++)
        {
            if (!e->mip[lv].empty() && TexPtrLiveInSlots(e->mip[lv].data()))
            {
                live = true;
                break;
            }
        }
        if (!live) s_texPixels.erase(it);
    }
    s_stats.texCacheEntries = s_texPixels.size();
}

void BindHostTex(GfxTexBind& t, HostTexPixels& px)
{
    const uint32_t levels = px.levels;
    t.levels = levels;
    t.w = px.mipW[0];
    t.h = px.mipH[0];
    t.rgba = px.mip[0].data();
    t.mipW[0] = px.mipW[0];
    t.mipH[0] = px.mipH[0];
    t.mipRgba[0] = px.mip[0].data();
    for (uint32_t lv = 1; lv < 16; lv++)
    {
        if (lv < levels)
        {
            t.mipRgba[lv] = px.mip[lv].data();
            t.mipW[lv] = px.mipW[lv];
            t.mipH[lv] = px.mipH[lv];
        }
        else
        {
            t.mipRgba[lv] = nullptr;
            t.mipW[lv] = 0;
            t.mipH[lv] = 0;
        }
    }
    if (!px.ready) RebuildUpload(px);
    t.nativeUpload = &px.upload;
    s_stats.texUploadNative++;
}

bool SealTex(GfxDrawBatch& batch)
{
    if (NativeRender_TexIsSealed(batch))
    {
        s_stats.texAlreadySealed++;
        return true;
    }

    const unsigned slot = s_texWrite % 2u;
    TexSealSlot& dst = s_texSlots[slot];
    s_texSealGen++;

    for (int m = 0; m < 8; m++)
    {
        GfxTexBind t = batch.tex[m]; // value-copy sampler + identity
        if (!t.use)
        {
            dst.binds[m] = {};
            continue;
        }

        s_stats.texMapsSealed++;
        s_stats.sampSealed++; // wrap/filter/LOD already snapshotted in `t`

        if (t.efbCopyAddr)
        {
            t.rgba = nullptr;
            t.nativeUpload = nullptr;
            for (auto& p : t.mipRgba)
                p = nullptr;
            dst.binds[m] = t;
            s_stats.texEfbSealed++;
            continue;
        }

        if (!t.rgba)
        {
            // Identity-only (VkGx tex-cache hit / no upload payload this flush).
            t.nativeUpload = nullptr;
            for (auto& p : t.mipRgba)
                p = nullptr;
            dst.binds[m] = t;
            s_stats.texIdentityOnly++;
            continue;
        }

        const uint32_t levels = std::max(1u, std::min(t.levels, 16u));
        uint64_t needBytes = 0;
        for (uint32_t lv = 0; lv < levels; lv++)
        {
            const uint32_t mw = lv == 0 ? t.w : (t.mipW[lv] ? t.mipW[lv] : 0);
            const uint32_t mh = lv == 0 ? t.h : (t.mipH[lv] ? t.mipH[lv] : 0);
            if (!mw || !mh)
            {
                s_stats.texSealFails++;
                return false;
            }
            const uint64_t nb = (uint64_t)mw * mh * sizeof(uint32_t);
            if (nb / sizeof(uint32_t) / mw != mh)
            {
                s_stats.texSealFails++;
                return false;
            }
            needBytes += nb;
        }
        if (needBytes == 0 || needBytes > kMaxTexEntryBytes)
        {
            s_stats.texSealFails++;
            return false;
        }

        if (PtrInHostTex(t.rgba))
        {
            // Already host pixels (A7n direct decode or re-seal). Attach Upload if missing.
            const uint64_t hk = MixTexId(t.key, t.contentHash);
            auto it = s_texPixels.find(hk);
            if (it != s_texPixels.end() && it->second && it->second->key == t.key &&
                it->second->contentHash == t.contentHash)
            {
                HostTexPixels* px = it->second.get();
                px->lastGen = s_texSealGen;
                if (!px->ready) RebuildUpload(*px);
                BindHostTex(t, *px);
                s_stats.texSealShared++;
                dst.binds[m] = t;
                continue;
            }
            // Pointer in cache under a different mix — keep pointers, no Upload.
            dst.binds[m] = t;
            s_stats.texSealShared++;
            continue;
        }

        const uint64_t hk = MixTexId(t.key, t.contentHash);
        HostTexPixels* px = nullptr;
        auto it = s_texPixels.find(hk);
        if (it != s_texPixels.end() && it->second && it->second->key == t.key &&
            it->second->contentHash == t.contentHash && it->second->levels == levels &&
            it->second->ready)
        {
            px = it->second.get();
            s_stats.texSealShared++;
        }
        else
        {
            try
            {
                auto owned = std::make_unique<HostTexPixels>();
                owned->key = t.key;
                owned->contentHash = t.contentHash;
                owned->levels = levels;
                for (uint32_t lv = 0; lv < levels; lv++)
                {
                    const uint32_t* srcPx = lv == 0 ? t.rgba : t.mipRgba[lv];
                    const uint32_t mw = lv == 0 ? t.w : t.mipW[lv];
                    const uint32_t mh = lv == 0 ? t.h : t.mipH[lv];
                    if (!srcPx)
                    {
                        s_stats.texSealFails++;
                        return false;
                    }
                    owned->mipW[lv] = mw;
                    owned->mipH[lv] = mh;
                    owned->mip[lv].resize((size_t)mw * mh);
                    std::memcpy(owned->mip[lv].data(), srcPx, (size_t)mw * mh * sizeof(uint32_t));
                }
                RebuildUpload(*owned);
                px = owned.get();
                s_texPixels[hk] = std::move(owned);
                s_stats.texPixelSeals++;
                s_stats.texSealBytes += needBytes;
            }
            catch (const std::bad_alloc&)
            {
                s_stats.texSealFails++;
                return false;
            }
        }

        px->lastGen = s_texSealGen;
        BindHostTex(t, *px);
        dst.binds[m] = t;
    }

    for (int m = 0; m < 8; m++)
        batch.tex[m] = dst.binds[m];
    s_texWrite++;
    s_stats.texCacheEntries = s_texPixels.size();
    PruneTexCache();
    return true;
}

} // namespace (pause for A7n Prepare/Finish/Abandon — resumed below)

bool NativeRender_PrepareTexDecode(uint64_t key, uint64_t contentHash, uint32_t w, uint32_t h,
                                   uint32_t levels, bool isIndexed, NativeTexDecodeTarget& out)
{
    out = {};
    s_stats.texDecodePrepare++;
    levels = std::max(1u, std::min(levels, 16u));
    if (!w || !h || w > 1024 || h > 1024)
    {
        s_stats.texDecodeFail++;
        return false;
    }

    uint32_t mipW[16]{}, mipH[16]{};
    uint64_t needBytes = 0;
    uint32_t lw = w, lh = h;
    for (uint32_t lv = 0; lv < levels; lv++)
    {
        mipW[lv] = lw;
        mipH[lv] = lh;
        const uint64_t nb = (uint64_t)lw * lh * sizeof(uint32_t);
        if (lw == 0 || lh == 0 || nb / sizeof(uint32_t) / lw != lh)
        {
            s_stats.texDecodeFail++;
            return false;
        }
        needBytes += nb;
        lw = std::max(1u, lw / 2);
        lh = std::max(1u, lh / 2);
    }
    if (needBytes == 0 || needBytes > kMaxTexEntryBytes)
    {
        s_stats.texDecodeFail++;
        return false;
    }

    const uint64_t hk = MixTexId(key, contentHash);
    auto it = s_texPixels.find(hk);
    if (it != s_texPixels.end() && it->second && it->second->key == key &&
        it->second->contentHash == contentHash && it->second->levels == levels &&
        it->second->ready && it->second->mipW[0] == w && it->second->mipH[0] == h)
    {
        HostTexPixels* px = it->second.get();
        out.hit = true;
        out.levels = levels;
        out.upload = &px->upload;
        for (uint32_t lv = 0; lv < levels; lv++)
        {
            out.mip[lv] = px->mip[lv].data();
            out.mipW[lv] = px->mipW[lv];
            out.mipH[lv] = px->mipH[lv];
        }
        s_stats.texDecodeHit++;
        return true;
    }

    try
    {
        auto owned = std::make_unique<HostTexPixels>();
        owned->key = key;
        owned->contentHash = contentHash;
        owned->levels = levels;
        owned->isIndexed = isIndexed ? 1 : 0;
        owned->ready = 0;
        for (uint32_t lv = 0; lv < levels; lv++)
        {
            owned->mipW[lv] = mipW[lv];
            owned->mipH[lv] = mipH[lv];
            owned->mip[lv].resize((size_t)mipW[lv] * mipH[lv]);
        }
        HostTexPixels* px = owned.get();
        s_texPixels[hk] = std::move(owned);
        out.hit = false;
        out.levels = levels;
        for (uint32_t lv = 0; lv < levels; lv++)
        {
            out.mip[lv] = px->mip[lv].data();
            out.mipW[lv] = px->mipW[lv];
            out.mipH[lv] = px->mipH[lv];
        }
        s_stats.texDecodeMiss++;
        s_stats.texDirectDecodeBytes += needBytes;
        s_stats.texCacheEntries = s_texPixels.size();
        return true;
    }
    catch (const std::bad_alloc&)
    {
        s_stats.texDecodeFail++;
        return false;
    }
}

bool NativeRender_FinishTexDecode(uint64_t key, uint64_t contentHash, NativeTexture::Upload& outUpload)
{
    const uint64_t hk = MixTexId(key, contentHash);
    auto it = s_texPixels.find(hk);
    if (it == s_texPixels.end() || !it->second || it->second->key != key ||
        it->second->contentHash != contentHash || it->second->levels == 0)
    {
        s_stats.texDecodeFail++;
        return false;
    }
    HostTexPixels& e = *it->second;
    RebuildUpload(e);
    if (!NativeTexture::Validate(e.upload))
    {
        e.ready = 0;
        s_stats.texDecodeFail++;
        return false;
    }
    outUpload = e.upload;
    s_stats.texDecodeFinish++;
    return true;
}

void NativeRender_AbandonTexDecode(uint64_t key, uint64_t contentHash)
{
    const uint64_t hk = MixTexId(key, contentHash);
    auto it = s_texPixels.find(hk);
    if (it == s_texPixels.end() || !it->second) return;
    if (it->second->key != key || it->second->contentHash != contentHash) return;
    if (it->second->ready) return; // never drop a published entry
    if (TexPtrLiveInSlots(it->second->mip[0].data())) return;
    s_texPixels.erase(it);
    s_stats.texCacheEntries = s_texPixels.size();
}

namespace
{
// A7d/A90: canonical shader identity (shared) + per-draw material parameters (ping-pong).
struct HostShaderIdentity
{
    NativeShader::MaterialSnapshot snap{};
    uint64_t hash = 0;
    uint64_t lastGen = 0;
    // A112: Program is a pure function of MaterialSnapshot — cache interned IR once.
    const NativeShader::Program* program = nullptr;
};

std::unordered_map<uint64_t, std::unique_ptr<HostShaderIdentity>> s_shaderIds;
uint64_t s_matSealGen = 0;
constexpr size_t kMaxShaderIds = 4096;
// A114: last HostShaderIdentity — consecutive draws usually share MaterialSnapshot (matShare≈100%).
HostShaderIdentity* s_stickyShaderId = nullptr;

// A112: FromLegacyConstants is a pure function of vs/ps — sticky memo across MaterialIsSealed misses.
struct StickyMatParams
{
    bool valid = false;
    VSConstants vs{};
    PSConstants ps{};
    NativeShader::Parameters params{};
    uint64_t paramGeneration = 0; // A128
};
StickyMatParams s_stickyMatParams{};

struct MaterialSlot
{
    NativeShader::MaterialSnapshot materialSnap{};
    VSKey vsKey{};
    PSKey psKey{};
    VSConstants vs{};
    PSConstants ps{};
    NativeShader::Parameters shaderParams{};
    bool hasShaderParams = false;
    uint64_t paramGeneration = 0; // A128
    GfxTopo topo = GfxTopo::TriList;
    GfxCull cull = GfxCull::None;
    GfxViewport viewport{};
    GfxScissor scissor{};
    bool depthTest = true;
    bool depthWrite = true;
    uint8_t depthCompare = 3;
    bool blendEnable = false;
    uint16_t blendMode = 0;
    uint8_t colorWriteMask = 0xF;
    uint8_t pixelFormat = 0;
    NativePipeline::StateSnapshot pipelineSnap{};
    bool hasShaderKeys = false;
    HostShaderIdentity* id = nullptr;
    const NativeShader::Program* nativeShader = nullptr;
};
MaterialSlot s_matSlots[2]{};
unsigned s_matWrite = 0;
uint64_t s_paramContentGen = 0; // A128: bumps on newly derived shaderParams

uint64_t Fnv1a64(const void* data, size_t n)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

uint64_t MixShaderHash(uint64_t vsH, uint64_t psH)
{
    return vsH ^ (psH * 0x9E3779B97F4A7C15ull);
}

bool KeysMatchIdentity(const GfxDrawBatch& batch, const HostShaderIdentity& id)
{
    return batch.hasShaderKeys && batch.materialSnap.sealed && batch.materialSnap == id.snap;
}

// A118: match result + miss reason for SealMaterial diagnostics (no extra memcmp pass).
enum class SlotMatch : uint8_t
{
    Hit = 0,
    MissVsPs = 1,
    MissSnap = 2,
    MissRaster = 3,
    MissOther = 4
};

SlotMatch ClassifySlotMatch(const GfxDrawBatch& batch, const MaterialSlot& s)
{
    if (!s.hasShaderKeys || !batch.hasShaderKeys) return SlotMatch::MissOther;
    auto paramsOk = [&]() -> bool {
        // A110: Flush never pre-fills shaderParams (hasShaderParams stays false until Apply).
        // Derived params are a pure function of vs/ps — equality of vs/ps is sufficient.
        if (MatSealReuseEnabled())
        {
            if (s.hasShaderParams && batch.hasShaderParams && batch.shaderParams != s.shaderParams)
                return false;
            if (!s.hasShaderParams && batch.hasShaderParams) return false;
            return true;
        }
        return s.hasShaderParams && batch.hasShaderParams && batch.shaderParams == s.shaderParams;
    };
    auto rasterOk = [&]() -> bool {
        return batch.topo == s.topo && batch.cull == s.cull && batch.depthTest == s.depthTest &&
               batch.depthWrite == s.depthWrite && batch.depthCompare == s.depthCompare &&
               batch.blendEnable == s.blendEnable && batch.blendMode == s.blendMode &&
               batch.colorWriteMask == s.colorWriteMask && batch.pixelFormat == s.pixelFormat &&
               std::memcmp(&batch.viewport, &s.viewport, sizeof(GfxViewport)) == 0 &&
               std::memcmp(&batch.scissor, &s.scissor, sizeof(GfxScissor)) == 0 &&
               batch.pipelineSnap == s.pipelineSnap;
    };
    if (MatSlotFastEnabled())
    {
        // A114: high-churn fields first — MaterialSnapshot usually matches while vs/ps differ.
        if (std::memcmp(&batch.vs, &s.vs, sizeof(VSConstants)) != 0) return SlotMatch::MissVsPs;
        if (std::memcmp(&batch.ps, &s.ps, sizeof(PSConstants)) != 0) return SlotMatch::MissVsPs;
        if (!rasterOk()) return SlotMatch::MissRaster;
        if (!(batch.materialSnap == s.materialSnap)) return SlotMatch::MissSnap;
        if (!paramsOk()) return SlotMatch::MissOther;
        return SlotMatch::Hit;
    }
    // Pre-A114 order (snap first) for SCR_A114_MAT_SLOT_FAST=0 baselines.
    if (!(batch.materialSnap == s.materialSnap)) return SlotMatch::MissSnap;
    if (std::memcmp(&batch.vs, &s.vs, sizeof(VSConstants)) != 0) return SlotMatch::MissVsPs;
    if (std::memcmp(&batch.ps, &s.ps, sizeof(PSConstants)) != 0) return SlotMatch::MissVsPs;
    if (!paramsOk()) return SlotMatch::MissOther;
    if (!rasterOk()) return SlotMatch::MissRaster;
    return SlotMatch::Hit;
}

bool ParamsMatchSlot(const GfxDrawBatch& batch, const MaterialSlot& s)
{
    return ClassifySlotMatch(batch, s) == SlotMatch::Hit;
}

void ApplyMaterialSlot(GfxDrawBatch& batch, const MaterialSlot& s)
{
    batch.materialSnap = s.materialSnap;
    batch.vsKey = s.vsKey;
    batch.psKey = s.psKey;
    batch.vs = s.vs;
    batch.ps = s.ps;
    batch.hasShaderKeys = s.hasShaderKeys;
    batch.shaderParams = s.shaderParams;
    batch.hasShaderParams = s.hasShaderParams;
    batch.paramGeneration = s.paramGeneration;
    batch.nativeShader = s.nativeShader;
    batch.topo = s.topo;
    batch.cull = s.cull;
    batch.viewport = s.viewport;
    batch.scissor = s.scissor;
    batch.depthTest = s.depthTest;
    batch.depthWrite = s.depthWrite;
    batch.depthCompare = s.depthCompare;
    batch.blendEnable = s.blendEnable;
    batch.blendMode = s.blendMode;
    batch.colorWriteMask = s.colorWriteMask;
    batch.pixelFormat = s.pixelFormat;
    batch.pipelineSnap = s.pipelineSnap;
}

// A114: Flush already owns snap/vs/ps/viewport/pipeline on the batch. After ParamsMatchSlot
// (already-sealed) or after filling the slot from the batch (miss), only params + Program
// need to be written back for AssembleDrawPacket.
void ApplyMaterialSlotParamsOnly(GfxDrawBatch& batch, const MaterialSlot& s)
{
    batch.shaderParams = s.shaderParams;
    batch.hasShaderParams = s.hasShaderParams;
    batch.paramGeneration = s.paramGeneration;
    batch.nativeShader = s.nativeShader;
    batch.hasShaderKeys = s.hasShaderKeys;
    s_stats.matSlotPartialApply++;
}

void PruneShaderIds()
{
    if (s_shaderIds.size() <= kMaxShaderIds) return;
    std::vector<std::pair<uint64_t, uint64_t>> ages;
    ages.reserve(s_shaderIds.size());
    for (auto& kv : s_shaderIds)
        ages.push_back({kv.second->lastGen, kv.first});
    std::sort(ages.begin(), ages.end());
    for (auto& a : ages)
    {
        if (s_shaderIds.size() <= kMaxShaderIds / 2) break;
        auto it = s_shaderIds.find(a.second);
        if (it == s_shaderIds.end()) continue;
        HostShaderIdentity* id = it->second.get();
        bool live = false;
        for (unsigned s = 0; s < 2; s++)
        {
            if (s_matSlots[s].id == id)
            {
                live = true;
                break;
            }
        }
        if (!live)
        {
            if (it->second.get() == s_stickyShaderId) s_stickyShaderId = nullptr;
            s_shaderIds.erase(it);
        }
    }
    s_stats.shaderIdentities = s_shaderIds.size();
}

bool SealMaterial(GfxDrawBatch& batch)
{
    // Empty geometry or no keys: VkGx_Draw early-outs / notes unsupported — nothing to seal.
    if (batch.indexCount == 0 || !batch.hasShaderKeys)
    {
        s_stats.matEmpty++;
        return true;
    }
    const bool slotFast = MatSlotFastEnabled();
    const bool matOpt = MatSealOptEnabled();
    // A118: when every live slot missed on vs/ps, sticky/last-slot param reuse cannot hit —
    // skip the redundant 736 B memcmp (+ sticky 1.5 KiB refresh) on the miss fill.
    bool missVsPsAll = false;
    {
        // Single scan: A110 restore + A114 avoid a second ParamsMatchSlot pass.
        // A118: probe last-written slot first (ping-pong) — same equality, faster hits.
        const uint64_t tMatch0 = MonoNsPacket();
        MaterialSlot* hit = nullptr;
        unsigned order[2] = {0, 1};
        if (matOpt)
        {
            order[0] = (s_matWrite + 1u) % 2u; // last filled
            order[1] = s_matWrite % 2u;
            s_stats.matMatchLastFirst++;
        }
        uint8_t nVsPs = 0, nSnap = 0, nRaster = 0, nOther = 0, nLive = 0;
        for (unsigned oi = 0; oi < 2; oi++)
        {
            const unsigned s = order[oi];
            if (!s_matSlots[s].hasShaderKeys) continue; // cold empty ping-pong slot
            nLive++;
            const SlotMatch m = ClassifySlotMatch(batch, s_matSlots[s]);
            if (m == SlotMatch::Hit && s_matSlots[s].id &&
                KeysMatchIdentity(batch, *s_matSlots[s].id))
            {
                hit = &s_matSlots[s];
                break;
            }
            switch (m)
            {
            case SlotMatch::MissVsPs: nVsPs++; break;
            case SlotMatch::MissSnap: nSnap++; break;
            case SlotMatch::MissRaster: nRaster++; break;
            default: nOther++; break;
            }
        }
        s_stats.sealMatMatchNs += MonoNsPacket() - tMatch0;
        if (hit)
        {
            s_stats.matAlreadySealed++;
            const uint64_t tAp0 = MonoNsPacket();
            if (slotFast)
                ApplyMaterialSlotParamsOnly(batch, *hit);
            else
                ApplyMaterialSlot(batch, *hit);
            s_stats.sealMatApplyNs += MonoNsPacket() - tAp0;
            return true;
        }
        // Dominant miss class among live slots (TR1: almost always vs/ps constants).
        if (nLive == 0) s_stats.matMissOther++;
        else if (nVsPs == nLive)
        {
            s_stats.matMissVsPs++;
            missVsPsAll = true;
        }
        else if (nSnap) s_stats.matMissSnap++;
        else if (nRaster) s_stats.matMissRaster++;
        else s_stats.matMissOther++;
    }

    // A90: sealed MaterialSnapshot is authoritative. Tests that only fill VSKey/PSKey
    // still work via SnapshotFromGxKeys (not FromGxKeys Program lowering).
    if (!batch.materialSnap.sealed)
        NativeShader::SnapshotFromGxKeys(batch.vsKey, batch.psKey, batch.materialSnap);
    if (!batch.materialSnap.sealed)
    {
        s_stats.matSealFails++;
        return false;
    }
    const NativeShader::MaterialSnapshot& snap = batch.materialSnap;
    const uint64_t tId0 = MonoNsPacket();
    HostShaderIdentity* id = nullptr;
    // A114: sticky identity when the previous miss shared this exact MaterialSnapshot —
    // skips Hash + unordered_map (matShare≈100% on TR1; consecutive snaps often identical).
    if (slotFast && s_stickyShaderId && s_stickyShaderId->snap == snap)
    {
        id = s_stickyShaderId;
        s_stats.matSealShared++;
        s_stats.matIdStickyReuse++;
    }
    else
    {
        const uint64_t hk = NativeShader::Hash(snap);
        auto it = s_shaderIds.find(hk);
        if (it != s_shaderIds.end() && it->second && it->second->snap == snap)
        {
            id = it->second.get();
            s_stats.matSealShared++;
        }
        else
        {
            if (it != s_shaderIds.end() && it->second && !(it->second->snap == snap))
            {
                for (auto& kv : s_shaderIds)
                {
                    if (kv.second && kv.second->snap == snap)
                    {
                        id = kv.second.get();
                        s_stats.matSealShared++;
                        break;
                    }
                }
            }
            if (!id)
            {
                try
                {
                    auto owned = std::make_unique<HostShaderIdentity>();
                    owned->snap = snap;
                    owned->hash = hk;
                    id = owned.get();
                    uint64_t storeKey = hk;
                    if (it != s_shaderIds.end() && it->second && !(it->second->snap == snap))
                    {
                        storeKey = hk ^ (s_matSealGen + 1) ^ 0xA7DA7DA7DA7DA7DAull;
                        while (s_shaderIds.count(storeKey))
                            storeKey ^= (storeKey << 1) | 1;
                    }
                    s_shaderIds[storeKey] = std::move(owned);
                    s_stats.matSealBytes += sizeof(NativeShader::MaterialSnapshot);
                }
                catch (const std::bad_alloc&)
                {
                    s_stats.sealMatIdNs += MonoNsPacket() - tId0;
                    s_stats.matSealFails++;
                    return false;
                }
            }
        }
        if (slotFast) s_stickyShaderId = id;
    }
    s_stats.sealMatIdNs += MonoNsPacket() - tId0;

    s_matSealGen++;
    id->lastGen = s_matSealGen;

    const uint64_t tFill0 = MonoNsPacket();
    const unsigned slot = s_matWrite % 2u;
    MaterialSlot& dst = s_matSlots[slot];
    dst.id = id;
    dst.materialSnap = id->snap;
    // A114: Flush already derived keys from the same sealed snap — copy instead of rebuild.
    if (slotFast && batch.hasShaderKeys)
    {
        dst.vsKey = batch.vsKey;
        dst.psKey = batch.psKey;
    }
    else
        NativeShader::GxKeysFromSnapshot(id->snap, dst.vsKey, dst.psKey);
    dst.vs = batch.vs;
    dst.ps = batch.ps;
    // A7o: host-native parameter snapshot from boundary FillVS/FillPS values.
    // A112: skip FromLegacyConstants when vs/ps match the last sealed params (pure function).
    // A118: MissVsPs-all → reuse impossible; skip sticky memcmp. Opt path uses last-written
    // slot for rare raster-only reuse (no separate 1.5 KiB sticky refresh on every miss).
    {
        const uint64_t tPar0 = MonoNsPacket();
        bool reused = false;
        if (MatMissReuseEnabled())
        {
            if (matOpt && missVsPsAll)
            {
                // Match already proved vs/ps differ from every live slot — reuse impossible.
                s_stats.matParamReuseSkip++;
            }
            else if (matOpt)
            {
                const MaterialSlot& prev = s_matSlots[(s_matWrite + 1u) % 2u];
                if (prev.hasShaderParams &&
                    std::memcmp(&batch.vs, &prev.vs, sizeof(VSConstants)) == 0 &&
                    std::memcmp(&batch.ps, &prev.ps, sizeof(PSConstants)) == 0)
                {
                    dst.shaderParams = prev.shaderParams;
                    dst.paramGeneration = prev.paramGeneration;
                    s_stats.matParamReuse++;
                    reused = true;
                }
            }
            else if (s_stickyMatParams.valid &&
                     std::memcmp(&batch.vs, &s_stickyMatParams.vs, sizeof(VSConstants)) == 0 &&
                     std::memcmp(&batch.ps, &s_stickyMatParams.ps, sizeof(PSConstants)) == 0)
            {
                dst.shaderParams = s_stickyMatParams.params;
                dst.paramGeneration = s_stickyMatParams.paramGeneration;
                s_stats.matParamReuse++;
                reused = true;
            }
        }

        if (!reused)
        {
            // A118: bulk layout memcpy into the slot (no temporary Parameters return).
            NativeShader::FromLegacyConstantsInto(batch.vs, batch.ps, dst.shaderParams, matOpt);
            dst.paramGeneration = ++s_paramContentGen;
            if (matOpt) s_stats.matParamBulkCopy++;
            if (!matOpt)
            {
                s_stickyMatParams.vs = batch.vs;
                s_stickyMatParams.ps = batch.ps;
                s_stickyMatParams.params = dst.shaderParams;
                s_stickyMatParams.paramGeneration = dst.paramGeneration;
                s_stickyMatParams.valid = true;
            }
            s_stats.paramSeals++;
            s_stats.paramSealBytes += sizeof(NativeShader::Parameters);
        }
        dst.hasShaderParams = true;
        s_stats.sealMatParamNs += MonoNsPacket() - tPar0;
    }
    dst.topo = batch.topo;
    dst.cull = batch.cull;
    dst.viewport = batch.viewport;
    dst.scissor = batch.scissor;
    dst.depthTest = batch.depthTest;
    dst.depthWrite = batch.depthWrite;
    dst.depthCompare = batch.depthCompare;
    dst.blendEnable = batch.blendEnable;
    dst.blendMode = batch.blendMode;
    dst.colorWriteMask = batch.colorWriteMask;
    dst.pixelFormat = batch.pixelFormat;
    dst.pipelineSnap = batch.pipelineSnap;
    dst.hasShaderKeys = true;
    s_stats.sealMatSlotFillNs += MonoNsPacket() - tFill0;

    // A90: MaterialSnapshot → Program directly (no FromGxKeys on normal path).
    // A112: HostShaderIdentity caches the interned Program (pure function of snap).
    {
        const uint64_t tIr0 = MonoNsPacket();
        if (MatMissReuseEnabled() && id->program)
        {
            dst.nativeShader = id->program;
            s_stats.matIrReuse++;
            if (batch.nativeVertexLayout && dst.nativeShader)
            {
                std::string err;
                if (!NativeVertex::MatchesShader(*batch.nativeVertexLayout, *dst.nativeShader, &err))
                    s_stats.vertLayoutMatchFails++;
            }
        }
        else
        {
            NativeShader::Program prog{};
            std::string err;
            if (!NativeShader::FromMaterialSnapshot(dst.materialSnap, prog, &err))
            {
                s_stats.shaderIrFails++;
                dst.nativeShader = nullptr;
            }
            else
            {
                const uint64_t beforeHits = NativeShader::Stats().cacheHits;
                const uint64_t beforeMiss = NativeShader::Stats().cacheMisses;
                dst.nativeShader = NativeShader::Intern(prog);
                s_stats.shaderIrTranslations++;
                if (NativeShader::Stats().cacheHits > beforeHits)
                    s_stats.shaderIrInternHits++;
                if (NativeShader::Stats().cacheMisses > beforeMiss)
                    s_stats.shaderIrInternMisses++;
                s_stats.shaderIrUnique = NativeShader::Stats().uniquePrograms;
                if (MatMissReuseEnabled())
                    id->program = dst.nativeShader;

                if (batch.nativeVertexLayout && dst.nativeShader &&
                    !NativeVertex::MatchesShader(*batch.nativeVertexLayout, *dst.nativeShader, &err))
                {
                    s_stats.vertLayoutMatchFails++;
                }
            }
        }
        s_stats.sealMatIrNs += MonoNsPacket() - tIr0;
    }
    {
        const uint64_t tAp0 = MonoNsPacket();
        // A114: slot was filled from this batch — only params + Program are new.
        if (slotFast)
            ApplyMaterialSlotParamsOnly(batch, dst);
        else
            ApplyMaterialSlot(batch, dst);
        s_stats.sealMatApplyNs += MonoNsPacket() - tAp0;
    }
    s_matWrite++;
    s_stats.matSeals++;
    s_stats.matSealBytes += sizeof(VSConstants) + sizeof(PSConstants);
    s_stats.shaderIdentities = s_shaderIds.size();
    PruneShaderIds();
    return true;
}
} // namespace

const NativeRenderStats& NativeRender_Stats() { return s_stats; }

void NativeRender_ResetStats()
{
    s_stats = {};
    s_xfSnapSrc = nullptr;
    s_xfSnapGen = 0;
    s_xfSnapValid = false;
    s_stickyPipe = {};
    s_stickyMatParams = {};
    s_stickyAsm = {};
    s_stickyShaderId = nullptr;
    s_stickyDraw = {};
    s_geom[0].indicesTrusted = false;
    s_geom[1].indicesTrusted = false;
    NativeLifetime::ClearRetainSticky();
}

void NativeRender_NotePipeSnapGenReuse() { s_stats.pipeSnapGenReuse++; }

bool NativeRender_XfIsSealed(const GfxDrawBatch& batch) { return batch.xfmem == s_xfSnap; }

bool NativeRender_GeomIsSealed(const GfxDrawBatch& batch)
{
    return GeomPointsAtSlot(batch, 0) || GeomPointsAtSlot(batch, 1);
}

bool NativeRender_TexIsSealed(const GfxDrawBatch& batch)
{
    for (int m = 0; m < 8; m++)
    {
        if (!MapIsSealed(batch.tex[m])) return false;
    }
    return true;
}

bool NativeRender_MaterialIsSealed(const GfxDrawBatch& batch)
{
    if (batch.indexCount == 0) return true;
    if (!batch.hasShaderKeys) return false;
    for (unsigned s = 0; s < 2; s++)
    {
        if (ParamsMatchSlot(batch, s_matSlots[s]) && s_matSlots[s].id &&
            KeysMatchIdentity(batch, *s_matSlots[s].id))
            return true;
    }
    return false;
}

bool NativeRender_DrawCommandIsSealed(const GfxDrawBatch& batch)
{
    if (batch.indexCount == 0) return batch.nativeDraw == nullptr;
    if (!batch.nativeDraw) return false;
    return batch.nativeDraw->indexCount == batch.indexCount &&
           batch.nativeDraw->vertexCount == batch.vertCount &&
           batch.nativeDraw->vertexLayout == batch.nativeVertexLayout &&
           NativeDraw::TopologyFromUint8((uint8_t)batch.topo) == batch.nativeDraw->topology;
}

bool NativeRender_PipelineIsSealed(const GfxDrawBatch& batch)
{
    if (batch.indexCount == 0) return batch.nativePipeline == nullptr;
    if (!batch.nativePipeline) return false;
    return batch.nativePipeline->layout == batch.nativeVertexLayout &&
           batch.nativePipeline->topology ==
               (batch.nativeDraw ? batch.nativeDraw->topology
                                 : NativeDraw::TopologyFromUint8((uint8_t)batch.topo)) &&
           batch.nativePipeline->schemaVersion == 3;
}

uint64_t NativeRender_HashShaderKeys(const VSKey& vs, const PSKey& ps)
{
    return MixShaderHash(Fnv1a64(&vs, sizeof(vs)), Fnv1a64(&ps, sizeof(ps)));
}

namespace
{
bool SealDrawCommand(GfxDrawBatch& batch)
{
    if (batch.indexCount == 0)
    {
        batch.nativeDraw = nullptr;
        return true;
    }
    if (batch.nativeDraw)
    {
        s_stats.drawCmdAlreadySealed++;
        return true;
    }
    if (!batch.indices || !NativeRender_GeomIsSealed(batch))
    {
        s_stats.drawCmdSealFails++;
        return false;
    }

    const bool sealOpt = SealOptEnabled();
    const NativeDraw::Topology topo = NativeDraw::TopologyFromUint8((uint8_t)batch.topo);
    const uint32_t stride =
        batch.nativeVertexLayout
            ? batch.nativeVertexLayout->stride
            : (batch.vertStride ? batch.vertStride : (uint32_t)sizeof(HostVertex));

    // A115: sticky Command when draw identity matches (pure function of topo/counts/layout).
    if (sealOpt && s_stickyDraw.valid && s_stickyDraw.cmd &&
        s_stickyDraw.topology == topo && s_stickyDraw.indexCount == batch.indexCount &&
        s_stickyDraw.vertCount == batch.vertCount && s_stickyDraw.stride == stride &&
        s_stickyDraw.layout == batch.nativeVertexLayout)
    {
        batch.nativeDraw = s_stickyDraw.cmd;
        s_stats.drawCmdStickyReuse++;
        s_stats.indexedDraws++;
        if (topo == NativeDraw::Topology::TriangleList) s_stats.topoTri++;
        else if (topo == NativeDraw::Topology::LineList) s_stats.topoLine++;
        else s_stats.topoPoint++;
        batch.topo = (topo == NativeDraw::Topology::LineList)   ? GfxTopo::LineList
                     : (topo == NativeDraw::Topology::PointList) ? GfxTopo::PointList
                                                                 : GfxTopo::TriList;
        return true;
    }

    std::string err;
    bool trusted = false;
    if (sealOpt)
    {
        for (unsigned s = 0; s < 2; s++)
        {
            if (GeomPointsAtSlot(batch, s) && s_geom[s].indicesTrusted)
            {
                trusted = true;
                break;
            }
        }
    }
    if (trusted)
        s_stats.indexValidationSkip++;
    else
    {
        if (!NativeDraw::ValidateU32Indices(batch.indices, batch.indexCount, batch.vertCount, &err))
        {
            s_stats.indexValidationFails++;
            s_stats.drawCmdSealFails++;
            ClearGeomPointers(batch);
            return false;
        }
        s_stats.indexValidations++;
    }

    NativeDraw::Command cmd{};
    if (!NativeDraw::BuildCommand(topo, NativeDraw::IndexType::U32, batch.indexCount, batch.vertCount,
                                  stride, batch.nativeVertexLayout, cmd, &err))
    {
        s_stats.drawCmdSealFails++;
        ClearGeomPointers(batch);
        return false;
    }

    const uint64_t beforeHits = NativeDraw::GetStats().internHits;
    const uint64_t beforeMiss = NativeDraw::GetStats().internMisses;
    batch.nativeDraw = NativeDraw::Intern(cmd);
    if (NativeDraw::GetStats().internHits > beforeHits)
        (void)0;
    if (NativeDraw::GetStats().internMisses > beforeMiss)
        (void)0;
    s_stats.drawCmdUnique = NativeDraw::GetStats().uniqueCommands;
    s_stats.drawCmdSeals++;
    s_stats.indexBytesSealed += cmd.indexByteSize;
    s_stats.indexedDraws++;
    if (topo == NativeDraw::Topology::TriangleList) s_stats.topoTri++;
    else if (topo == NativeDraw::Topology::LineList) s_stats.topoLine++;
    else s_stats.topoPoint++;

    if (sealOpt && batch.nativeDraw)
    {
        s_stickyDraw.valid = true;
        s_stickyDraw.topology = topo;
        s_stickyDraw.indexCount = batch.indexCount;
        s_stickyDraw.vertCount = batch.vertCount;
        s_stickyDraw.stride = stride;
        s_stickyDraw.layout = batch.nativeVertexLayout;
        s_stickyDraw.cmd = batch.nativeDraw;
    }

    // Keep GfxTopo in sync with sealed command (D3D / diagnostics).
    batch.topo = (topo == NativeDraw::Topology::LineList)   ? GfxTopo::LineList
                 : (topo == NativeDraw::Topology::PointList) ? GfxTopo::PointList
                                                             : GfxTopo::TriList;
    return true;
}
} // namespace

namespace
{
uint64_t Fnv1a64Keys(const void* data, size_t n)
{
    const auto* p = static_cast<const uint8_t*>(data);
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; i++)
    {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

bool StickyPipeMatches(const GfxDrawBatch& batch, NativeDraw::Topology topo,
                       NativeRenderTarget::ColorFormat colorFmt,
                       NativeRenderTarget::DepthFormat depthFmt, uint8_t samples)
{
    if (!s_stickyPipe.valid || !s_stickyPipe.desc) return false;
    // An unsealed snapshot means the seal reads blend/depth/cull from the batch's own fields
    // (SnapshotFromLegacyBatch), which the snapshot compare below cannot see.
    if (!batch.pipelineSnap.sealed) return false;
    if (!(batch.pipelineSnap == s_stickyPipe.snap)) return false;
    if (batch.nativeShader != s_stickyPipe.shader) return false;
    if (!batch.nativeVertexLayout || !s_stickyPipe.layout) return false;
    // A115: interned Layout* identity — skip Hash/eq when pointers match.
    if (batch.nativeVertexLayout != s_stickyPipe.layout)
    {
        const uint64_t lh = NativeVertex::Hash(*batch.nativeVertexLayout);
        if (lh != s_stickyPipe.layoutHash) return false;
        if (!(*batch.nativeVertexLayout == *s_stickyPipe.layout)) return false;
    }
    if (topo != s_stickyPipe.topology) return false;
    if (colorFmt != s_stickyPipe.colorFormat || depthFmt != s_stickyPipe.depthFormat ||
        samples != s_stickyPipe.sampleCount)
        return false;
    return true;
}

bool SealPipeline(GfxDrawBatch& batch)
{
    if (batch.indexCount == 0)
    {
        batch.nativePipeline = nullptr;
        return true;
    }
    if (batch.nativePipeline)
    {
        s_stats.pipeAlreadySealed++;
        return true;
    }
    if (!batch.nativeDraw || !batch.nativeVertexLayout)
    {
        s_stats.pipeSealFails++;
        ClearGeomPointers(batch);
        return false;
    }

    const NativeDraw::Topology topo = batch.nativeDraw->topology;
    NativeRenderTarget::ColorFormat colorFmt = NativeRenderTarget::ColorFormat::B8G8R8A8_Unorm;
    NativeRenderTarget::DepthFormat depthFmt = NativeRenderTarget::DepthFormat::D32_Sfloat;
    uint8_t samples = 1;
    if (const NativeRenderTarget::Target* rt = NativeRenderTarget::CurrentPrimary())
    {
        colorFmt = rt->compat.colorFormat;
        depthFmt = rt->compat.depthFormat;
        samples = rt->compat.sampleCount ? rt->compat.sampleCount : 1;
    }

    // A111: complete Description identity sticky reuse — Intern already hits ~99.9%;
    // sealPipeMs is dominated by repeated FromSealedBatch + Intern hash/eq per draw.
    if (PipeSealReuseEnabled() &&
        StickyPipeMatches(batch, topo, colorFmt, depthFmt, samples))
    {
        batch.nativePipeline = s_stickyPipe.desc;
        s_stats.pipeStickyReuse++;
        return true;
    }

    // A87: module-cache / pipeline identity from sealed NativeShader IR hashes when present.
    // Impossible guest keys (FromGxKeys fail) keep GX-key hashes so pipeline seal still works;
    // Vulkan then skips the draw (no GX-key GLSL compile).
    const uint64_t vsH = batch.nativeShader ? NativeShader::Hash(batch.nativeShader->vs)
                                            : Fnv1a64Keys(&batch.vsKey, sizeof(batch.vsKey));
    const uint64_t psH = batch.nativeShader ? NativeShader::Hash(batch.nativeShader->ps)
                                            : Fnv1a64Keys(&batch.psKey, sizeof(batch.psKey));

    NativePipeline::Description desc{};
    std::string err;
    const uint64_t tFb0 = MonoNsPacket();
    if (!NativePipeline::FromSealedBatch(batch, vsH, psH, desc, &err))
    {
        s_stats.sealPipeFromBatchNs += MonoNsPacket() - tFb0;
        s_stats.pipeSealFails++;
        ClearGeomPointers(batch);
        return false;
    }
    s_stats.sealPipeFromBatchNs += MonoNsPacket() - tFb0;

    const uint64_t beforeHits = NativePipeline::GetStats().internHits;
    const uint64_t beforeMiss = NativePipeline::GetStats().internMisses;
    const uint64_t tIn0 = MonoNsPacket();
    batch.nativePipeline = NativePipeline::Intern(desc);
    s_stats.sealPipeInternNs += MonoNsPacket() - tIn0;
    if (NativePipeline::GetStats().internHits > beforeHits) s_stats.pipeInternHits++;
    if (NativePipeline::GetStats().internMisses > beforeMiss) s_stats.pipeInternMisses++;
    s_stats.pipeUnique = NativePipeline::GetStats().uniqueDescriptions;
    s_stats.pipeSeals++;
    if (PipeSealReuseEnabled())
        s_stats.pipeStickyMiss++;

    if (PipeSealReuseEnabled() && batch.nativePipeline)
    {
        s_stickyPipe.valid = true;
        s_stickyPipe.snap = batch.pipelineSnap;
        s_stickyPipe.shader = batch.nativeShader;
        s_stickyPipe.shaderHash = batch.nativeShader ? NativeShader::Hash(*batch.nativeShader) : 0;
        s_stickyPipe.layout = batch.nativeVertexLayout;
        s_stickyPipe.layoutHash = NativeVertex::Hash(*batch.nativeVertexLayout);
        s_stickyPipe.topology = topo;
        s_stickyPipe.colorFormat = colorFmt;
        s_stickyPipe.depthFormat = depthFmt;
        s_stickyPipe.sampleCount = samples;
        s_stickyPipe.desc = batch.nativePipeline;
    }
    return true;
}
} // namespace

bool NativeRender_SealDrawBatch(GfxDrawBatch& batch)
{
    const uint64_t tXf0 = MonoNsPacket();
    SealXf(batch);
    s_stats.sealXfNs += MonoNsPacket() - tXf0;

    const uint64_t tG0 = MonoNsPacket();
    if (!SealGeom(batch)) return false;
    s_stats.sealGeomNs += MonoNsPacket() - tG0;

    const uint64_t tCmd0 = MonoNsPacket();
    if (!SealDrawCommand(batch)) return false;
    s_stats.sealCmdNs += MonoNsPacket() - tCmd0;

    const uint64_t tTex0 = MonoNsPacket();
    if (!SealTex(batch)) return false;
    s_stats.sealTexNs += MonoNsPacket() - tTex0;

    const uint64_t tM0 = MonoNsPacket();
    if (!SealMaterial(batch)) return false;
    s_stats.sealMatNs += MonoNsPacket() - tM0;

    const uint64_t tP0 = MonoNsPacket();
    if (!SealPipeline(batch)) return false;
    s_stats.sealPipeNs += MonoNsPacket() - tP0;
    return true;
}

namespace
{
NativeDrawPacket s_lastPacket{};
} // namespace

bool NativeRender_AssembleDrawPacket(const GfxDrawBatch& sealedBatch, NativeDrawPacket& out)
{
    const uint64_t tAsmAll0 = MonoNsPacket();
    const bool sealOpt = SealOptEnabled();
    // A117: capture prior LastDrawPacket payload identity before A115 clears sealed.
    const bool priorSealedNonEmpty =
        PacketCopyOptEnabled() && (&out == &s_lastPacket) && out.sealed && out.indexCount != 0;
    // A115: skip 5 KiB memset on the hot path — every field is assigned below;
    // BuildBindings / BuildPacketRetains clear their own outputs. Empty packets still zero.
    if (!sealOpt || sealedBatch.indexCount == 0)
        std::memset(&out, 0, sizeof(out));
    out.schemaVersion = 1;
    out.sealed = 0;

    if (sealedBatch.indexCount == 0)
    {
        out.sealed = 1;
        out.indexCount = 0;
        s_stats.packetEmpty++;
        s_stats.packetSeals++;
        if (&out != &s_lastPacket) s_lastPacket = out;
        return true;
    }
    if (sealOpt) s_stats.asmMemsetSkip++;

    // Atomic completeness: A7b/A7g–A7k seals must be present. XF and shader keys
    // may be absent in ownership unit tests; production Flush always supplies both.
    // Vulkan DrawPacket early-outs when hasShaderKeys is false (same as pre-A7l).
    if (!sealedBatch.verts || !sealedBatch.indices || !sealedBatch.nativeVertexLayout ||
        !sealedBatch.nativeDraw || !sealedBatch.nativePipeline)
    {
        s_stats.packetFails++;
        return false;
    }
    if (sealedBatch.nativeDraw->schemaVersion != 1 || sealedBatch.nativePipeline->schemaVersion != 3)
    {
        s_stats.packetFails++;
        return false;
    }
    if (sealedBatch.nativeDraw->indexCount != sealedBatch.indexCount ||
        sealedBatch.nativeDraw->vertexCount != sealedBatch.vertCount)
    {
        s_stats.packetFails++;
        return false;
    }

    const uint64_t tCopy0 = MonoNsPacket();
    // A117: SubmitDraw assembles into s_lastPacket — prior sealed payload may already match.
    // With A115 memset-skip, tex/params/keys remain from the previous assemble until overwritten.
    const bool copyOpt = priorSealedNonEmpty;

    out.verts = sealedBatch.verts;
    out.indices = sealedBatch.indices;
    out.vertCount = sealedBatch.vertCount;
    out.vertStride = sealedBatch.vertStride ? sealedBatch.vertStride : sealedBatch.nativeVertexLayout->stride;
    out.indexCount = sealedBatch.indexCount;
    out.layout = sealedBatch.nativeVertexLayout;
    out.draw = sealedBatch.nativeDraw;
    out.pipeline = sealedBatch.nativePipeline;
    out.shader = sealedBatch.nativeShader;

    out.xfmem = sealedBatch.xfmem;
    out.xfFloatCount = sealedBatch.xfFloatCount;
    out.xfDirty = sealedBatch.xfDirty ? 1 : 0;
    out.xfDirtyBegin = sealedBatch.xfDirtyBegin;
    out.xfDirtyEnd = sealedBatch.xfDirtyEnd;
    out.xfGeneration = sealedBatch.xfGeneration;

    out.hasShaderKeys = sealedBatch.hasShaderKeys ? 1 : 0;
    out.hasShaderParams = sealedBatch.hasShaderParams ? 1 : 0;
    out.paramGeneration = sealedBatch.paramGeneration;

    // A117 measured: params/keys memcmp cost ≥ assignment on TR1 (low skip rate for params).
    // Always assign; keep exclusive timers for the matched copy breakdown.
    {
        const uint64_t tP = MonoNsPacket();
        out.shaderParams = sealedBatch.shaderParams;
        s_stats.asmCopyParamsNs += MonoNsPacket() - tP;
    }
    {
        const uint64_t tK = MonoNsPacket();
        out.vsKey = sealedBatch.vsKey;
        out.psKey = sealedBatch.psKey;
        s_stats.asmCopyKeysNs += MonoNsPacket() - tK;
    }
    // A87: sealed IR is required for Vulkan compile; missing IR (FromGxKeys fail) still
    // assembles so the draw can be skipped without aborting the seal chain.
    if (out.hasShaderParams) s_stats.paramSerialize++;

    {
        const uint64_t tT = MonoNsPacket();
        bool skip = false;
        if (copyOpt && out.usedMaps == sealedBatch.usedMaps &&
            TexPayloadMatches(out.tex, sealedBatch.tex, sealedBatch.usedMaps))
        {
            skip = true;
            s_stats.asmTexCopySkip++;
        }
        if (!skip)
        {
            out.usedMaps = sealedBatch.usedMaps;
            for (int i = 0; i < 8; i++)
                out.tex[i] = sealedBatch.tex[i];
        }
        s_stats.asmCopyTexNs += MonoNsPacket() - tT;
    }
    out.viewport = sealedBatch.viewport;
    out.scissor = sealedBatch.scissor;
    s_stats.asmCopyNs += MonoNsPacket() - tCopy0;

    const bool asmReuse = AsmReuseEnabled();

    // A7p: intern resource layout from native shader IR; seal host bindings.
    // A113: Layout is a pure function of Program* — sticky-reuse when shader pointer matches.
    if (out.shader)
    {
        const uint64_t tLay0 = MonoNsPacket();
        if (asmReuse && s_stickyAsm.shader == out.shader && s_stickyAsm.resourceLayout)
        {
            out.resourceLayout = s_stickyAsm.resourceLayout;
            s_stats.asmLayoutReuse++;
        }
        else
        {
            NativeResource::Layout L = NativeResource::FromProgram(*out.shader);
            out.resourceLayout = NativeResource::Intern(L);
            s_stats.resLayouts++;
            s_stickyAsm.shader = out.shader;
            s_stickyAsm.resourceLayout = out.resourceLayout;
            s_stats.asmLayoutMiss++;
        }
        s_stats.asmLayoutNs += MonoNsPacket() - tLay0;

        const uint64_t tBind0 = MonoNsPacket();
        std::string bindErr;
        if (!NativeResource::BuildBindings(out.resourceLayout, out.tex, out.usedMaps,
                                           out.hasShaderParams != 0, out.resourceBindings, &bindErr))
        {
            s_stats.resBindFails++;
            s_stats.packetFails++;
            std::memset(&out, 0, sizeof(out));
            return false;
        }
        s_stats.resBinds++;
        s_stats.asmBindMiss++;
        s_stats.asmBindNs += MonoNsPacket() - tBind0;
    }

    // A7s: seal exact colour/depth attachments (primary EFB today).
    // A113: sticky-reuse SealPrimary when primary generation + pipeline pointer match.
    {
        const uint64_t tRt0 = MonoNsPacket();
        std::string rtErr;
        bool rtHit = false;
        const NativeRenderTarget::Target* live = NativeRenderTarget::CurrentPrimary();
        const uint64_t liveGen = live ? live->generation : 0;
        if (asmReuse && s_stickyAsm.renderTarget && s_stickyAsm.pipeline == out.pipeline &&
            live && liveGen == s_stickyAsm.primaryGen && s_stickyAsm.renderTarget->sealed)
        {
            out.renderTarget = s_stickyAsm.renderTarget;
            s_stats.asmRtReuse++;
            rtHit = true;
        }
        if (!rtHit)
        {
            out.renderTarget = NativeRenderTarget::SealPrimary(&rtErr);
            if (!out.renderTarget || !out.renderTarget->sealed)
            {
                s_stats.rtSealFails++;
                s_stats.packetFails++;
                std::memset(&out, 0, sizeof(out));
                return false;
            }
            if (out.pipeline)
            {
                NativeRenderTarget::Compatibility pipeCompat{};
                pipeCompat.schemaVersion = 1;
                pipeCompat.colorFormat = out.pipeline->colorFormat;
                pipeCompat.depthFormat = out.pipeline->depthFormat;
                pipeCompat.sampleCount = out.pipeline->sampleCount ? out.pipeline->sampleCount : 1;
                pipeCompat.hasColor = 1;
                pipeCompat.hasDepth = 1;
                if (!NativeRenderTarget::CompatibleWithPipeline(*out.renderTarget, pipeCompat, &rtErr))
                {
                    s_stats.rtSealFails++;
                    s_stats.packetFails++;
                    std::memset(&out, 0, sizeof(out));
                    return false;
                }
            }
            s_stats.rtSeals++;
            s_stats.rtPacketTargets++;
            s_stats.asmRtMiss++;
            if (asmReuse)
            {
                s_stickyAsm.renderTarget = out.renderTarget;
                s_stickyAsm.pipeline = out.pipeline;
                s_stickyAsm.primaryGen = live ? live->generation : (out.renderTarget ? out.renderTarget->generation : 0);
            }
        }
        s_stats.asmRtNs += MonoNsPacket() - tRt0;
    }

    // A7q: seal explicit retain table for every host resource the packet references.
    // A116: BuildPacketRetains sticky-reuses the sealed table when stable identity matches
    // and patches only geom/XF (those pointers flip every Sync draw).
    // A187: Sync DrawIndexedLive returns before next Flush — skip RetainTable (DrawPacket
    // does not consume it).
    if (!GfxNative_GxImmediateEnabled())
    {
        const uint64_t tRet0 = MonoNsPacket();
        std::string retainErr;
        const uint64_t beforeReuse = NativeLifetime::GetStats().retainStickyReuse;
        const uint64_t beforeMiss = NativeLifetime::GetStats().retainStickyMiss;
        const uint64_t beforeInPlace = NativeLifetime::GetStats().retainInPlacePatch;
        if (!NativeLifetime::BuildPacketRetains(out, out.resourceRetains, &retainErr))
        {
            s_stats.resRetainFails++;
            s_stats.packetFails++;
            std::memset(&out, 0, sizeof(out));
            return false;
        }
        s_stats.resRetains++;
        if (NativeLifetime::GetStats().retainStickyReuse > beforeReuse) s_stats.asmRetainReuse++;
        if (NativeLifetime::GetStats().retainStickyMiss > beforeMiss) s_stats.asmRetainMiss++;
        if (NativeLifetime::GetStats().retainInPlacePatch > beforeInPlace)
            s_stats.asmRetainInPlace += NativeLifetime::GetStats().retainInPlacePatch - beforeInPlace;
        s_stats.asmRetainNs += MonoNsPacket() - tRet0;
    }
    else
    {
        out.resourceRetains = {};
        out.resourceRetains.schemaVersion = 1;
        out.resourceRetains.sealed = 1;
    }

    out.sealed = 1;
    s_stats.packetSeals++;
    if (&out != &s_lastPacket)
    {
        const uint64_t tLast0 = MonoNsPacket();
        s_lastPacket = out;
        s_stats.asmLastCopyNs += MonoNsPacket() - tLast0;
    }
    (void)tAsmAll0;
    return true;
}

bool NativeRender_DrawPacketIsComplete(const NativeDrawPacket& packet)
{
    if (packet.schemaVersion != 1 || !packet.sealed) return false;
    if (packet.indexCount == 0) return true;
    if (!(packet.verts && packet.indices && packet.layout && packet.draw && packet.pipeline &&
          packet.draw->schemaVersion == 1 && packet.pipeline->schemaVersion == 3 &&
          packet.draw->indexCount == packet.indexCount &&
          packet.draw->vertexCount == packet.vertCount))
        return false;
    // A7p: when a shader IR is present, resource layout/bindings must be sealed.
    if (packet.shader)
    {
        if (!packet.resourceLayout || !packet.resourceBindings.sealed) return false;
        if (packet.resourceBindings.layout != packet.resourceLayout) return false;
    }
    // A7q: non-empty draws must carry a sealed retain table covering core refs.
    if (!packet.resourceRetains.sealed) return false;
    if (!NativeLifetime::ValidateRetains(packet.resourceRetains, nullptr)) return false;
    // A7s: non-empty draws must name their exact target.
    if (!packet.renderTarget || !packet.renderTarget->sealed) return false;
    return true;
}

const NativeDrawPacket& NativeRender_LastDrawPacket() { return s_lastPacket; }

namespace
{
bool ThinPacketStableValid(const NativeDrawPacket& pkt)
{
    if (!pkt.sealed || pkt.indexCount == 0) return false;
    if (!pkt.pipeline || !pkt.shader || !pkt.resourceLayout || !pkt.renderTarget ||
        !pkt.renderTarget->sealed || !pkt.resourceBindings.sealed || !pkt.resourceRetains.sealed)
        return false;
    if (pkt.resourceBindings.layout != pkt.resourceLayout) return false;
    const NativeRenderTarget::Target* live = NativeRenderTarget::CurrentPrimary();
    if (!live || live->generation != pkt.renderTarget->generation) return false;
    return true;
}

// A162: refresh shaderParams from live vs/ps using A112/A118 sticky reuse.
void ThinRefreshShaderParams(GfxDrawBatch& batch, NativeDrawPacket& pkt)
{
    const bool matOpt = MatSealOptEnabled();
    bool reused = false;
    if (MatMissReuseEnabled())
    {
        if (matOpt)
        {
            const MaterialSlot& prev = s_matSlots[(s_matWrite + 1u) % 2u];
            if (prev.hasShaderParams &&
                std::memcmp(&batch.vs, &prev.vs, sizeof(VSConstants)) == 0 &&
                std::memcmp(&batch.ps, &prev.ps, sizeof(PSConstants)) == 0)
            {
                pkt.shaderParams = prev.shaderParams;
                pkt.paramGeneration = prev.paramGeneration;
                reused = true;
            }
        }
        else if (s_stickyMatParams.valid &&
                 std::memcmp(&batch.vs, &s_stickyMatParams.vs, sizeof(VSConstants)) == 0 &&
                 std::memcmp(&batch.ps, &s_stickyMatParams.ps, sizeof(PSConstants)) == 0)
        {
            pkt.shaderParams = s_stickyMatParams.params;
            pkt.paramGeneration = s_stickyMatParams.paramGeneration;
            reused = true;
        }
    }
    if (!reused)
    {
        NativeShader::FromLegacyConstantsInto(batch.vs, batch.ps, pkt.shaderParams, matOpt);
        pkt.paramGeneration = ++s_paramContentGen;
        if (matOpt) s_stats.matParamBulkCopy++;
        else
        {
            s_stickyMatParams.vs = batch.vs;
            s_stickyMatParams.ps = batch.ps;
            s_stickyMatParams.params = pkt.shaderParams;
            s_stickyMatParams.paramGeneration = pkt.paramGeneration;
            s_stickyMatParams.valid = true;
        }
        s_stats.paramSeals++;
        s_stats.paramSealBytes += sizeof(NativeShader::Parameters);
    }
    else
        s_stats.matParamReuse++;
    pkt.hasShaderParams = 1;
    batch.shaderParams = pkt.shaderParams;
    batch.hasShaderParams = true;
    batch.paramGeneration = pkt.paramGeneration;
    batch.nativeShader = pkt.shader;
    batch.nativePipeline = pkt.pipeline;
}

// A162 thin outcome for SubmitDraw.
enum class ThinTry : uint8_t
{
    NotAttempted = 0, // fall through to full SealDrawBatch
    PartialSealed = 1 // geom/xf/cmd sealed; finish SealTex/Mat/Pipe then Assemble
};
} // namespace

bool NativeRender_SubmitDraw(GfxDrawBatch& batch, std::string& error)
{
    // A189: sealed SubmitDraw is opt-out — when A187 on, use live path (same as Flush).
    if (GfxNative_GxImmediateEnabled())
        return NativeRender_SubmitDrawLive(batch, error);

    ThinTry thin = ThinTry::NotAttempted;
    const bool a181 = GfxNative_ImmediateFlushEnabled();
    if (ThinFlushEnabled() && batch.thinFlushCandidate && batch.indexCount != 0)
    {
        // A167/A168: mat/pipe gens must match last sealed draw — vs/ps keys omit blend/Z.
        // A168: do not require thinTexGen — ThinTexKeyMatches covers tex identity; tex-gen
        // bumps from TX_INVAL alone previously forced full Seal→Assemble for unchanged maps.
        // A181: DX11 parity — drop matGen gate (shader keys + ThinRefresh cover material);
        // keep pipeGen (blend/Z/cull not in vs/ps keys).
        const bool keysTexOk =
            batch.hasShaderKeys && (batch.vsKey == s_lastPacket.vsKey) &&
            (batch.psKey == s_lastPacket.psKey) && ThinTexKeyMatches(s_lastPacket, batch) &&
            ThinPacketStableValid(s_lastPacket);
        const bool thinIdOk =
            a181 ? (s_thinIdValid && batch.thinPipeGen == s_thinIdPipeGen)
                 : (s_thinIdValid && batch.thinMatGen == s_thinIdMatGen &&
                    batch.thinPipeGen == s_thinIdPipeGen);
        // A183: keys/tex stable but blend/Z pipeGen churn — SealPipeline + thin, not Assemble.
        const bool pipeOnlyRefresh = a181 && GfxNative_PipeThinRefreshEnabled() && s_thinIdValid &&
                                     keysTexOk && batch.thinPipeGen != s_thinIdPipeGen;
        if ((!thinIdOk && !pipeOnlyRefresh) || !keysTexOk)
        {
            s_stats.thinMiss++;
            if (a181) GfxNative_NoteA181ImmediateMiss();
        }
        else
        {
            const uint64_t tThin0 = MonoNsPacket();
            {
                const uint64_t tXf0 = MonoNsPacket();
                SealXf(batch);
                s_stats.sealXfNs += MonoNsPacket() - tXf0;
            }
            {
                const uint64_t tG0 = MonoNsPacket();
                if (!SealGeom(batch))
                {
                    error = "NativeRender: thin seal geom failed";
                    s_stats.drawFails++;
                    s_stats.thinMiss++;
                    if (a181) GfxNative_NoteA181ImmediateMiss();
                    return false;
                }
                s_stats.sealGeomNs += MonoNsPacket() - tG0;
            }
            {
                const uint64_t tCmd0 = MonoNsPacket();
                if (!SealDrawCommand(batch))
                {
                    error = "NativeRender: thin seal draw command failed";
                    s_stats.drawFails++;
                    s_stats.thinMiss++;
                    if (a181) GfxNative_NoteA181ImmediateMiss();
                    return false;
                }
                s_stats.sealCmdNs += MonoNsPacket() - tCmd0;
            }

            // Layout must match sealed packet (Intern pointer identity).
            if (!batch.nativeVertexLayout || batch.nativeVertexLayout != s_lastPacket.layout ||
                !batch.nativeDraw || !batch.verts || !batch.indices)
            {
                s_stats.thinMiss++;
                if (a181) GfxNative_NoteA181ImmediateMiss();
                thin = ThinTry::PartialSealed;
                s_stats.submitSealNs += MonoNsPacket() - tThin0; // partial so far; rest below
            }
            else
            {
                if (pipeOnlyRefresh)
                {
                    batch.nativeShader = s_lastPacket.shader;
                    batch.nativePipeline = nullptr;
                    if (!SealPipeline(batch))
                    {
                        error = "NativeRender: A183 pipe thin seal failed";
                        s_stats.drawFails++;
                        s_stats.thinMiss++;
                        if (a181) GfxNative_NoteA181ImmediateMiss();
                        return false;
                    }
                    s_lastPacket.pipeline = batch.nativePipeline;
                    GfxNative_NoteA183PipeThinRefresh();
                }
                NativeDrawPacket& pkt = s_lastPacket;
                pkt.verts = batch.verts;
                pkt.indices = batch.indices;
                pkt.vertCount = batch.vertCount;
                pkt.vertStride =
                    batch.vertStride ? batch.vertStride : batch.nativeVertexLayout->stride;
                pkt.indexCount = batch.indexCount;
                pkt.layout = batch.nativeVertexLayout;
                pkt.draw = batch.nativeDraw;
                pkt.xfmem = batch.xfmem;
                pkt.xfFloatCount = batch.xfFloatCount;
                pkt.xfDirty = batch.xfDirty ? 1 : 0;
                pkt.xfDirtyBegin = batch.xfDirtyBegin;
                pkt.xfDirtyEnd = batch.xfDirtyEnd;
                pkt.xfGeneration = batch.xfGeneration;
                pkt.viewport = batch.viewport;
                pkt.scissor = batch.scissor;
                ThinRefreshShaderParams(batch, pkt);

                // A181: Sync DrawIndexed returns before next Flush — skip retain rebuild /
                // ValidateRetains (DrawPacket does not consume RetainTable). =0 keeps A162
                // retain patch + completeness gate.
                if (!a181)
                {
                    std::string retainErr;
                    const uint64_t beforeInPlace = NativeLifetime::GetStats().retainInPlacePatch;
                    if (!NativeLifetime::BuildPacketRetains(pkt, pkt.resourceRetains, &retainErr))
                    {
                        error = retainErr.empty() ? "NativeRender: thin retain failed" : retainErr;
                        s_stats.resRetainFails++;
                        s_stats.drawFails++;
                        s_stats.thinMiss++;
                        return false;
                    }
                    s_stats.resRetains++;
                    if (NativeLifetime::GetStats().retainInPlacePatch > beforeInPlace)
                        s_stats.asmRetainInPlace +=
                            NativeLifetime::GetStats().retainInPlacePatch - beforeInPlace;

                    if (!NativeRender_DrawPacketIsComplete(pkt))
                    {
                        error = "NativeRender: thin packet incomplete";
                        s_stats.drawFails++;
                        s_stats.thinMiss++;
                        return false;
                    }
                }
                else if (!pkt.sealed || !pkt.pipeline || !pkt.shader || !pkt.renderTarget ||
                         !pkt.draw || !pkt.layout)
                {
                    error = "NativeRender: A181 thin shell incomplete";
                    s_stats.drawFails++;
                    s_stats.thinMiss++;
                    GfxNative_NoteA181ImmediateMiss();
                    return false;
                }

                s_stats.thinSealNs += MonoNsPacket() - tThin0;
                s_stats.drawsSubmitted++;
                s_stats.packetSubmits++;

                const uint64_t tExec0 = MonoNsPacket();
                const bool drew =
                    a181 ? VkGx_DrawIndexedImmediate(pkt, error) : VkGx_DrawPacket(pkt, error);
                if (!drew)
                {
                    s_stats.drawFails++;
                    s_stats.thinMiss++;
                    if (a181) GfxNative_NoteA181ImmediateMiss();
                    return false;
                }
                s_stats.thinExecNs += MonoNsPacket() - tExec0;
                s_stats.thinHit++;
                if (a181) GfxNative_NoteA181ImmediateHit();
                s_thinIdValid = true;
                s_thinIdMatGen = batch.thinMatGen;
                s_thinIdPipeGen = batch.thinPipeGen;
                s_thinIdTexGen = batch.thinTexGen; // kept for diagnostics / future gates
                return true;
            }
        }
    }
    else if (a181 && batch.indexCount != 0)
    {
        GfxNative_NoteA181ImmediateMiss();
    }

    const uint64_t tSeal0 = MonoNsPacket();
    if (thin == ThinTry::PartialSealed)
    {
        if (!SealTex(batch) || !SealMaterial(batch) || !SealPipeline(batch))
        {
            error = "NativeRender: seal failed";
            s_stats.drawFails++;
            return false;
        }
    }
    else if (!NativeRender_SealDrawBatch(batch))
    {
        error = "NativeRender: seal failed";
        s_stats.drawFails++;
        return false;
    }
    s_stats.submitSealNs += MonoNsPacket() - tSeal0;

    const uint64_t tAsm0 = MonoNsPacket();
    // A113: assemble directly into s_lastPacket — Sync Execute finishes before return,
    // so RecordDraw's non-owning draw pointer remains valid; skips a 5 KiB mirror copy.
    if (!NativeRender_AssembleDrawPacket(batch, s_lastPacket))
    {
        error = "NativeRender: draw packet incomplete";
        s_stats.drawFails++;
        return false;
    }
    s_thinIdValid = true;
    s_thinIdMatGen = batch.thinMatGen;
    s_thinIdPipeGen = batch.thinPipeGen;
    s_thinIdTexGen = batch.thinTexGen;
    const uint64_t tAsm1 = MonoNsPacket();
    s_stats.packetSealNs += tAsm1 - tAsm0;
    s_stats.submitAssembleNs += tAsm1 - tAsm0;
    s_stats.drawsSubmitted++;
    s_stats.packetSubmits++;

    // A169/A181: DX11-like — sealed packet → DrawPacket / DrawIndexedImmediate (same as thin).
    // FrameCommand Record/Execute remains for Clear/EFB/XFB. A109 Sync: packet borrows
    // s_xfSnap + geom slots only until draw returns.
    if (DirectDrawPacketEnabled())
    {
        const uint64_t tExec0 = MonoNsPacket();
        const bool drew = a181 ? VkGx_DrawIndexedImmediate(s_lastPacket, error)
                               : VkGx_DrawPacket(s_lastPacket, error);
        if (!drew)
        {
            s_stats.drawFails++;
            s_stats.frameExecFails++;
            return false;
        }
        s_stats.submitExecNs += MonoNsPacket() - tExec0;
        s_stats.directDrawPacket++;
        return true;
    }

    // Legacy: record into ordered frame stream, then execute immediately (Sync).
    const uint64_t tRec0 = MonoNsPacket();
    NativeRender::FrameCommand cmd{};
    if (!NativeRender::RecordDraw(s_lastPacket, cmd, &error))
    {
        s_stats.drawFails++;
        s_stats.frameRecordFails++;
        return false;
    }
    const uint64_t tRec1 = MonoNsPacket();
    s_stats.submitRecordNs += tRec1 - tRec0;
    s_stats.frameCmds++;

    const uint64_t tExec0 = MonoNsPacket();
    if (!VkGx_ExecuteFrameCommand(cmd, error))
    {
        s_stats.drawFails++;
        s_stats.frameExecFails++;
        NativeRender::ReleaseExecutedCommand(cmd.ordinal);
        return false;
    }
    NativeRender::ReleaseExecutedCommand(cmd.ordinal);
    s_stats.submitExecNs += MonoNsPacket() - tExec0;
    return true;
}

bool NativeRender_SubmitDrawLive(GfxDrawBatch& batch, std::string& error)
{
    // A187: DX11 A4A shape — always attempt light geom/xf/cmd patch; ignore mat/pipe gens;
    // skip retain; DrawIndexedImmediate. Full Seal+Assemble (no retain) only on shell miss.
    GfxNative_NoteA187LiveDraw();
    if (batch.indexCount == 0) return true;

    const bool keysTexOk =
        batch.hasShaderKeys && s_thinIdValid && ThinPacketStableValid(s_lastPacket) &&
        (batch.vsKey == s_lastPacket.vsKey) && (batch.psKey == s_lastPacket.psKey) &&
        ThinTexKeyMatches(s_lastPacket, batch);

    SealXf(batch);
    if (!SealGeom(batch))
    {
        error = "NativeRender: A187 seal geom failed";
        s_stats.drawFails++;
        return false;
    }
    if (!SealDrawCommand(batch))
    {
        error = "NativeRender: A187 seal draw command failed";
        s_stats.drawFails++;
        return false;
    }

    if (keysTexOk && batch.nativeVertexLayout && batch.nativeVertexLayout == s_lastPacket.layout &&
        batch.nativeDraw && batch.verts && batch.indices)
    {
        if (batch.thinPipeGen != s_thinIdPipeGen && GfxNative_PipeThinRefreshEnabled())
        {
            batch.nativeShader = s_lastPacket.shader;
            batch.nativePipeline = nullptr;
            if (!SealPipeline(batch))
            {
                error = "NativeRender: A187 pipe refresh failed";
                s_stats.drawFails++;
                return false;
            }
            s_lastPacket.pipeline = batch.nativePipeline;
            GfxNative_NoteA183PipeThinRefresh();
        }

        NativeDrawPacket& pkt = s_lastPacket;
        pkt.verts = batch.verts;
        pkt.indices = batch.indices;
        pkt.vertCount = batch.vertCount;
        pkt.vertStride =
            batch.vertStride ? batch.vertStride : batch.nativeVertexLayout->stride;
        pkt.indexCount = batch.indexCount;
        pkt.layout = batch.nativeVertexLayout;
        pkt.draw = batch.nativeDraw;
        pkt.xfmem = batch.xfmem;
        pkt.xfFloatCount = batch.xfFloatCount;
        pkt.xfDirty = batch.xfDirty ? 1 : 0;
        pkt.xfDirtyBegin = batch.xfDirtyBegin;
        pkt.xfDirtyEnd = batch.xfDirtyEnd;
        pkt.xfGeneration = batch.xfGeneration;
        pkt.viewport = batch.viewport;
        pkt.scissor = batch.scissor;
        ThinRefreshShaderParams(batch, pkt);
        std::memcpy(pkt.tex, batch.tex, sizeof(pkt.tex));
        pkt.usedMaps = batch.usedMaps;

        if (!pkt.sealed || !pkt.pipeline || !pkt.draw || !pkt.layout)
        {
            error = "NativeRender: A187 thin shell incomplete";
            s_stats.drawFails++;
            return false;
        }
        // Prefer shader from last; DrawPacket can hash keys if missing IR allowed — keep Program*.
        if (!pkt.shader && batch.nativeShader) pkt.shader = batch.nativeShader;

        s_stats.drawsSubmitted++;
        s_stats.packetSubmits++;
        s_stats.thinHit++;
        if (!VkGx_DrawIndexedImmediate(pkt, error))
        {
            s_stats.drawFails++;
            return false;
        }
        s_thinIdValid = true;
        s_thinIdMatGen = batch.thinMatGen;
        s_thinIdPipeGen = batch.thinPipeGen;
        s_thinIdTexGen = batch.thinTexGen;
        return true;
    }

    // Shell miss: SealTex/Mat/Pipe + Assemble (retains skipped under A187) + live draw.
    if (!NativeRender_SealDrawBatch(batch))
    {
        error = "NativeRender: A187 seal failed";
        s_stats.drawFails++;
        return false;
    }
    if (!NativeRender_AssembleDrawPacket(batch, s_lastPacket))
    {
        error = "NativeRender: A187 assemble failed";
        s_stats.drawFails++;
        return false;
    }
    s_thinIdValid = true;
    s_thinIdMatGen = batch.thinMatGen;
    s_thinIdPipeGen = batch.thinPipeGen;
    s_thinIdTexGen = batch.thinTexGen;
    s_stats.drawsSubmitted++;
    s_stats.packetSubmits++;
    s_stats.directDrawPacket++;
    if (!VkGx_DrawIndexedImmediate(s_lastPacket, error))
    {
        s_stats.drawFails++;
        return false;
    }
    return true;
}

namespace
{
NativeClearRequest s_lastClear{};
NativeEfbCopyRequest s_lastEfb{};
NativeXfbPresentRequest s_lastXfb{};

bool ValidateClear(const NativeClearRequest& r, std::string& error)
{
    if (r.x1 < r.x0 || r.y1 < r.y0)
    {
        error = "NativeRender clear: inverted rectangle";
        return false;
    }
    if (!r.clearColor && !r.clearDepth && !r.clearStencil)
    {
        // Empty mask is a no-op success at seal time; execution still short-circuits.
        return true;
    }
    for (int i = 0; i < 4; i++)
    {
        if (!(r.color[i] >= -1.0f && r.color[i] <= 2.0f))
        {
            error = "NativeRender clear: color out of range";
            return false;
        }
    }
    if (!(r.depth >= 0.0f && r.depth <= 1.0f))
    {
        error = "NativeRender clear: depth out of range";
        return false;
    }
    return true;
}

bool ValidateEfb(const NativeEfbCopyRequest& r, std::string& error)
{
    if (r.sw <= 0 || r.sh <= 0)
    {
        error = "NativeRender efb: invalid dimensions";
        return false;
    }
    if (r.sx < 0 || r.sy < 0)
    {
        error = "NativeRender efb: negative origin";
        return false;
    }
    if (!r.destKey)
    {
        error = "NativeRender efb: missing destKey";
        return false;
    }
    if (r.sw > 1024 || r.sh > 1024)
    {
        error = "NativeRender efb: dimensions exceed EFB";
        return false;
    }
    return true;
}

bool ValidateXfb(const NativeXfbPresentRequest& r, std::string& error)
{
    if (r.sw <= 0 || r.sh <= 0)
    {
        error = "NativeRender xfb: invalid dimensions";
        return false;
    }
    if (r.sx < 0 || r.sy < 0)
    {
        error = "NativeRender xfb: negative origin";
        return false;
    }
    if (r.sw > 1024 || r.sh > 1024)
    {
        error = "NativeRender xfb: dimensions exceed EFB";
        return false;
    }
    return true;
}
} // namespace

bool NativeRender_SealClear(const NativeClearRequest& in, NativeClearRequest& out)
{
    std::string err;
    if (!ValidateClear(in, err))
    {
        s_stats.clearFails++;
        return false;
    }
    out = in;
    out.target = NativeRenderTarget::SealPrimary(&err);
    if (!out.target || !out.target->sealed)
    {
        s_stats.clearFails++;
        s_stats.rtSealFails++;
        out = {};
        return false;
    }
    s_lastClear = out;
    s_stats.clearSeals++;
    s_stats.rtSeals++;
    s_stats.rtClearTargets++;
    return true;
}

bool NativeRender_SealEfbCopy(const NativeEfbCopyRequest& in, NativeEfbCopyRequest& out)
{
    std::string err;
    if (!ValidateEfb(in, err))
    {
        s_stats.efbFails++;
        return false;
    }
    out = in;
    out.sourceTarget = NativeRenderTarget::SealPrimary(&err);
    if (!out.sourceTarget || !out.sourceTarget->sealed)
    {
        s_stats.efbFails++;
        s_stats.rtSealFails++;
        out = {};
        return false;
    }
    s_lastEfb = out;
    s_stats.efbSeals++;
    s_stats.rtSeals++;
    s_stats.rtEfbTargets++;
    const uint32_t tw = out.half ? (uint32_t)std::max(1, out.sw / 2) : (uint32_t)out.sw;
    const uint32_t th = out.half ? (uint32_t)std::max(1, out.sh / 2) : (uint32_t)out.sh;
    s_stats.efbBytes += (uint64_t)tw * (uint64_t)th * 4u;
    return true;
}

bool NativeRender_SealXfbPresent(const NativeXfbPresentRequest& in, NativeXfbPresentRequest& out)
{
    std::string err;
    if (!ValidateXfb(in, err))
    {
        s_stats.xfbFails++;
        return false;
    }
    out = in;
    s_lastXfb = out;
    s_stats.xfbSeals++;
    return true;
}

const NativeClearRequest& NativeRender_LastClear() { return s_lastClear; }
const NativeEfbCopyRequest& NativeRender_LastEfbCopy() { return s_lastEfb; }
const NativeXfbPresentRequest& NativeRender_LastXfbPresent() { return s_lastXfb; }

bool NativeRender_Clear(const NativeClearRequest& req, std::string& error)
{
    NativeClearRequest sealed{};
    if (!NativeRender_SealClear(req, sealed))
    {
        if (error.empty()) error = "NativeRender: clear seal failed";
        return false;
    }
    NativeRender::FrameCommand cmd{};
    if (!NativeRender::RecordClear(sealed, cmd, &error))
    {
        s_stats.clearFails++;
        s_stats.frameRecordFails++;
        return false;
    }
    s_stats.frameCmds++;
    if (!VkGx_IsActive())
    {
        s_stats.clearExecs++;
        return true;
    }
    if (!VkGx_ExecuteFrameCommand(cmd, error))
    {
        s_stats.clearFails++;
        s_stats.frameExecFails++;
        NativeRender::ReleaseExecutedCommand(cmd.ordinal);
        return false;
    }
    NativeRender::ReleaseExecutedCommand(cmd.ordinal);
    s_stats.clearExecs++;
    return true;
}

bool NativeRender_CopyEfb(const NativeEfbCopyRequest& req, std::string& error)
{
    NativeEfbCopyRequest sealed{};
    if (!NativeRender_SealEfbCopy(req, sealed))
    {
        if (error.empty()) error = "NativeRender: efb seal failed";
        return false;
    }
    NativeRender::FrameCommand cmd{};
    if (!NativeRender::RecordEfbCopy(sealed, cmd, &error))
    {
        s_stats.efbFails++;
        s_stats.frameRecordFails++;
        return false;
    }
    s_stats.frameCmds++;
    if (!VkGx_IsActive())
    {
        s_stats.efbExecs++;
        return true;
    }
    if (!VkGx_ExecuteFrameCommand(cmd, error))
    {
        s_stats.efbFails++;
        s_stats.frameExecFails++;
        NativeRender::ReleaseExecutedCommand(cmd.ordinal);
        return false;
    }
    NativeRender::ReleaseExecutedCommand(cmd.ordinal);
    s_stats.efbExecs++;
    return true;
}

bool NativeRender_PresentXfb(const NativeXfbPresentRequest& req, std::string& error)
{
    NativeXfbPresentRequest sealed{};
    if (!NativeRender_SealXfbPresent(req, sealed))
    {
        if (error.empty()) error = "NativeRender: xfb seal failed";
        return false;
    }
    NativeRender::FrameCommand cmd{};
    if (!NativeRender::RecordXfbPresent(sealed, cmd, &error))
    {
        s_stats.xfbFails++;
        s_stats.frameRecordFails++;
        return false;
    }
    s_stats.frameCmds++;
    if (!VkGx_IsActive())
    {
        s_stats.xfbExecs++;
        NativeRender::EndFrame(nullptr);
        s_stats.frameEnds++;
        return true;
    }
    if (!VkGx_ExecuteFrameCommand(cmd, error))
    {
        s_stats.xfbFails++;
        s_stats.frameExecFails++;
        NativeRender::ReleaseExecutedCommand(cmd.ordinal);
        return false;
    }
    NativeRender::ReleaseExecutedCommand(cmd.ordinal);
    s_stats.xfbExecs++;
    // XFB present closes the native frame boundary (ordering checkpoint).
    NativeRender::EndFrame(nullptr);
    s_stats.frameEnds++;
    return true;
}
