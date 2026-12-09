// GX -> native Vulkan renderer (A7v: D3D11 path removed).
#include "gx_state.h"
#include "gx_defer.h"
#include "gfx_backend.h"
#include "gfx_draw.h"
#include "native_render.h"
#include "../render/native_frame.h"
#include "shadergen.h"
#include "texture_decode.h"
#include "vertex_loader.h"
#include "../render/vulkan/vk_device.h"
#include "vk/vk_gx.h"
#include "gfx_native.h"
#include "gx_dl_replay.h"
#include "hires.h"
#include "../render/native_transform.h"
#include "../render/native_bp.h"
#include "../render/native_shader_ir.h"
#include "../render/native_pipeline.h"
#include "../platform/window.h"
#include "../tas/tas.h"
#include "../debug/a2g_natural_trace.h"
#include <algorithm>
#include <type_traits>
#include <thread>
#include <deque>
#include <condition_variable>
#include <atomic>
#include <mutex>
#include <filesystem>
#include "../config.h"
#include "../perf.h"
#include "video.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../platform/platform.h"
#include "../platform/image.h"
#include "../ui/overlay.h"
#include "../ui/overlay_vk.h"
#include "../debug/a1b_pose_capture.h"
#include "../debug/a1c_gx_capture.h"
#include "../debug/a2b_fifo_archive.h"
#include "../debug/a2c_scratch_replay.h"
#include "../debug/a3a_draw_attr.h"
#include "../debug/a3b_camera_interp.h"
#include "../debug/a3u_player_composite.h"
#include "../debug/a80_frame_health.h"
#include "../debug/a100_frame_progress.h"
#include "../audio/music_mod.h"
#include "../input/gamepad.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

// ------------------------------------------------------------------ constants / helpers
static constexpr int EFB_W = 640, EFB_H = 528;

static uint64_t Hash64(const void* data, size_t n, uint64_t seed = 0x9E3779B97F4A7C15ull)
{
    // 4 independent multiply/xorshift lanes over 32-byte blocks, then a scalar tail
    const uint8_t* p = (const uint8_t*)data;
    const uint64_t M = 0x9FB21C651E98DF25ull;
    uint64_t h0 = seed ^ (n * 0xff51afd7ed558ccdull), h1 = h0 ^ 0x2545F4914F6CDD1Dull, h2 = h0 ^ 0x632BE59BD9B4E019ull, h3 = h0 ^ 0x85EBCA77C2B2AE63ull;
    size_t i = 0;
    for (; i + 32 <= n; i += 32)
    {
        uint64_t v0, v1, v2, v3;
        memcpy(&v0, p + i, 8);
        memcpy(&v1, p + i + 8, 8);
        memcpy(&v2, p + i + 16, 8);
        memcpy(&v3, p + i + 24, 8);
        h0 = (h0 ^ v0) * M; h0 ^= h0 >> 29;
        h1 = (h1 ^ v1) * M; h1 ^= h1 >> 29;
        h2 = (h2 ^ v2) * M; h2 ^= h2 >> 29;
        h3 = (h3 ^ v3) * M; h3 ^= h3 >> 29;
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
        h = (h ^ p[i]) * 0x100000001B3ull;
    h ^= h >> 32;
    h *= M;
    h ^= h >> 29;
    return h;
}

template <typename K>
struct KeyHash
{
    size_t operator()(const K& k) const { return (size_t)Hash64(&k, sizeof(K)); }
};

static inline float AsFloat(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

// ------------------------------------------------------------------ device objects
static bool s_ready = false;
static bool s_replayIsolation = false;
static bool s_scratchSkipEfbTexCopy = false;
bool g_asyncShaders = true;
bool g_shaderPreload = true; // A7v: HLSL preload removed; flag kept for CLI compatibility
static int s_scale = 3;
struct A104CopyStats
{
    uint64_t xfbCalls = 0;
    uint64_t texCalls = 0;
    uint64_t clearCalls = 0;
    uint64_t xfbNs = 0;
    uint64_t texNs = 0;
    uint64_t hashNs = 0;
    uint64_t clearNs = 0;
    // A106: dest-RAM fingerprint Hash64 skipped vs computed at EFB→tex seal.
    uint64_t hashSkip = 0;
    uint64_t hashCompute = 0;
};
static A104CopyStats s_a104CopyStats{};

// A106: skip dest-RAM Hash64 at EFB→tex copy seal (default ON). Cross-frame EFB
// lookups without a sealed fingerprint miss safely (NativeEfb_FreshnessHit);
// same-frame and gxFrame==~0u bind hits are unchanged. SCR_A106_EFB_DEST_HASH_SKIP=0
// restores A7m boundary hashing for A/B.
static int EfbDestHashSkipEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_A106_EFB_DEST_HASH_SKIP");
        s = (e && e[0] == '0') ? 0 : 1;
        LOG_INFO("A106: EFB_DEST_HASH_SKIP={} — {}", s,
                 s ? "skip dest-RAM Hash64 at EFB→tex seal (cross-frame miss = safe)"
                   : "legacy A7m dest-RAM fingerprint at every EFB→tex");
    }
    return s;
}

// ------------------------------------------------------------------ TMEM (palettes)
static uint8_t s_tmem[1024 * 1024];

// ------------------------------------------------------------------ batch
enum class Topo { Tri, Line, Point, Invalid };
// Invalid is the only safe bind-cache sentinel. A3s used Tri, which is also the
// common GX draw topology — InvalidateHostBindCache then failed to force
// IASetPrimitiveTopology after DrawQuad left TRIANGLESTRIP bound, producing
// stretched/exploded geometry on the live XFB path (A3x).
static_assert(Topo::Invalid != Topo::Tri);
static_assert(Topo::Invalid != Topo::Line);
static_assert(Topo::Invalid != Topo::Point);
// default constructor leaves the vertex uninitialised so resize() does not zero it
struct BatchVertex : HostVertex { BatchVertex() {} };
static std::vector<BatchVertex> s_verts; // D3D11 HostVertex accumulation
static std::vector<uint32_t> s_indices;
static Topo s_topo = Topo::Tri;
static VertexLayout s_batchLayout;
static uint32_t s_batchComponents = 0;
// A7i: Vulkan accumulates packed verts directly in the A7b pending slot (no HostVertex[]).
static bool s_vkPackedAccum = false;
static void ClearVertexAccum();
static bool s_xfDirty = true;
static uint32_t s_xfDirtyBegin = 0;  // inclusive float index into xfmem
static uint32_t s_xfDirtyEnd = 0;    // exclusive; 0/0 ⇒ full 0x680 upload
static uint64_t s_xfGeneration = 1;  // A5n: bumped on every MarkXfDirtyRange / full invalidate
// A140: bumped on TX_INVALTAGS / TLUT / TX BP / EFB tex-copy — Flush tex sticky identity.
static uint64_t s_a140TexGen = 1;
// A5k: set by GX_ApplyIndexedXf around Render_Flush for origin counters / opt.
static bool s_flushFromIndexedXf = false;
// A140: sticky InputSnapshot for consecutive draws with identical CP/VAT/XF mat inputs.
static NativeVertex::InputSnapshot s_a140InputSnap{};
// A184: pointer identity for layout sticky (DL vatCache slots are stable).
static const VertexLayout* s_a140InputLayoutPtr = nullptr;
static int s_a140InputVat = -1;
static VertexLayout s_a140InputLayout{};
static uint32_t s_a140InputBases[12]{};
static uint32_t s_a140InputStrides[12]{};
static uint32_t s_a140InputMatA = 0, s_a140InputMatB = 0;
static bool s_a140InputValid = false;
// A140/A160: last Flush prep reusable when mat/pipe/tex (+ xf) gens + scissor/offset match.
// A160: xf mem gen no longer blocks mat/pipe/tex reuse — live FillVS + viewport always run.
struct A140FlushSticky
{
    bool valid = false;
    uint64_t matGen = 0;
    uint64_t pipeGen = 0;
    uint64_t texGen = 0;
    uint64_t xfGen = 0;     // A140 strict / A160 sticky refresh only
    uint64_t xfRegGen = 0;  // A160: material XF regs (chan/texmtx) identity
    uint32_t bp20 = 0, bp21 = 0, bp59 = 0;
    uint32_t components = 0;
    uint32_t cullKey = 0;
    uint32_t usedMaps = 0;
    GfxViewport viewport{};
    GfxScissor scissor{};
    VSConstants vs{};
    float flipX = 1.0f, flipY = 1.0f;
    NativeShader::MaterialSnapshot materialSnap{};
    NativePipeline::StateSnapshot pipelineSnap{};
    GfxTexBind tex[8]{};
    uint32_t texW[8]{};
    uint32_t texH[8]{};
    bool hasShaderKeys = false;
    VSKey vsKey{};
    PSKey psKey{};
};
static A140FlushSticky s_a140FlushSticky{};
// A3s mid-stage CPU timers (ns); reset via Render_MidProfReset.
static uint64_t s_midFlushNs = 0, s_midXfUploadNs = 0, s_midDrawDecodeNs = 0, s_midFlushPrepNs = 0;
static uint64_t s_midFlushCount = 0, s_midDrawCount = 0, s_midDrawIndexed = 0;
static uint64_t s_frameFlushNs = 0, s_frameXfUploadNs = 0, s_frameFlushPrepNs = 0;
static uint64_t s_frameFlushCount = 0, s_frameDrawIndexed = 0;
static int s_midProf = -1;
static int s_submitProf = -1;
static int s_frameProf = -1;
// A3s/A3t: skip redundant D3D11 binds across consecutive Flush() calls.
static void* s_boundVS = nullptr;
static void* s_boundPS = nullptr;
static Topo s_boundTopo = Topo::Invalid;
static uint32_t s_boundCull = ~0u;
static uint32_t s_boundUsedMaps = ~0u;
static void* s_boundSrvs[8]{};
static void* s_boundSamps[8]{};
static float s_boundVp[4] = { -1, -1, -1, -1 };
static int s_boundScissor[4] = { -1, -1, -1, -1 };
static void* s_boundBlend = nullptr;
static void* s_boundDepth = nullptr;
static void* s_boundRtv = nullptr;
static void* s_boundDsv = nullptr;
static void* s_boundLayout = nullptr;
static bool s_boundVsCb = false, s_boundPsCb = false, s_boundXfSrv = false;
static VSConstants s_lastVsCb{};
static PSConstants s_lastPsCb{};
static bool s_haveVsCb = false, s_havePsCb = false;
static uint32_t s_texFp[8]{};
static uint32_t s_texDimW[8]{}, s_texDimH[8]{};
static bool s_texFpValid = false;
static uint64_t s_vsFillFp = 0, s_psFillFp = 0;
static bool s_haveVsFillFp = false, s_havePsFillFp = false;
static RenderSubmitProf s_submit{};
// A3t: async GPU timestamps around mid scratch replay (double-buffered).
static void* s_midDj[2]{}, *s_midTs0[2]{}, *s_midTs1[2]{};
static int s_midGpuW = 0;
static bool s_midGpuPending[2]{};
static uint64_t s_midGpuNsLast = 0;

static bool FrameProfOn()
{
    if (s_frameProf < 0)
    {
        const char* e = std::getenv("SCR_FRAME_PROFILE");
        s_frameProf = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s_frameProf != 0;
}

static bool MidProfOn()
{
    if (s_midProf < 0)
    {
        const char* e = std::getenv("SCR_MID_PROFILE");
        s_midProf = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s_midProf != 0;
}

static bool SubmitProfOn()
{
    if (s_submitProf < 0)
    {
        const char* e = std::getenv("SCR_D3D11_SUBMIT_PROFILE");
        s_submitProf = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return s_submitProf != 0 || MidProfOn() || FrameProfOn();
}

static bool FlushCpuProfOn() { return MidProfOn() || FrameProfOn(); }

static void InvalidateHostBindCache()
{
    s_boundVS = nullptr;
    s_boundPS = nullptr;
    s_boundTopo = Topo::Invalid;
    s_boundCull = ~0u;
    s_boundUsedMaps = ~0u;
    s_boundVp[0] = s_boundVp[1] = s_boundVp[2] = s_boundVp[3] = -1.f;
    s_boundScissor[0] = s_boundScissor[1] = s_boundScissor[2] = s_boundScissor[3] = -1;
    s_boundBlend = nullptr;
    s_boundDepth = nullptr;
    s_boundRtv = nullptr;
    s_boundDsv = nullptr;
    s_boundLayout = nullptr;
    s_boundVsCb = s_boundPsCb = s_boundXfSrv = false;
    s_haveVsCb = s_havePsCb = false;
    s_texFpValid = false;
    s_haveVsFillFp = s_havePsFillFp = false;
    for (int i = 0; i < 8; i++)
    {
        s_boundSrvs[i] = nullptr;
        s_boundSamps[i] = nullptr;
        s_texFp[i] = 0;
        s_texDimW[i] = s_texDimH[i] = 0;
    }
}

void Render_InvalidateHostBindCache() { InvalidateHostBindCache(); }

void Render_InvalidateTextureCache()
{
    // BP 0x66 TX_INVALTAGS: drop sampler/fingerprint bind cache so the next draw
    // re-resolves textures. Host RAM-keyed entries remain content-valid.
    s_texFpValid = false;
    InvalidateHostBindCache();
    Render_A140NoteTexStateChange();
}

void Render_ClearA140DlLayoutPtr() { s_a140InputLayoutPtr = nullptr; }

void Render_A140NoteTexStateChange()
{
    s_a140TexGen++;
    s_a140FlushSticky.valid = false;
}

static void MarkXfDirtyRange(uint32_t addr, uint32_t count)
{
    s_xfDirty = true;
    s_xfGeneration++;
    if (addr >= 0x680u) return;
    uint32_t end = addr + count;
    if (end > 0x680u) end = 0x680u;
    if (s_xfDirtyEnd == 0 && s_xfDirtyBegin == 0)
    {
        s_xfDirtyBegin = addr;
        s_xfDirtyEnd = end;
        return;
    }
    if (addr < s_xfDirtyBegin) s_xfDirtyBegin = addr;
    if (end > s_xfDirtyEnd) s_xfDirtyEnd = end;
}
static std::vector<uint8_t> s_skip;

// ------------------------------------------------------------------ textures

static uint64_t s_efbCopyGenCounter = 1;
static uint32_t s_frame = 0;
static uint32_t EfbCopyKey(uint32_t ea)
{
    if (!ea) return 0;
    const uint32_t hi = ea >> 28;
    if (hi == 0x8 || hi == 0x9 || hi == 0xC || hi == 0xD)
        return ea;
    return 0x80000000u | (ea & 0x1FFFFFFFu);
}
static std::vector<uint32_t> s_decodeBuf;

void Renderer_Init()
{
    LOG_INFO("renderer backend: vulkan (A7v Vulkan-only; no D3D11)");
    if (!Window_Create(g_videoConfig.windowWidth, g_videoConfig.windowHeight, g_videoConfig.fullscreen))
        FATAL("renderer=vulkan: window create failed");
    VkInitOptions vopt{};
    vopt.windowHandle = Window_Handle();
    vopt.vsync = g_videoConfig.vsync;
    vopt.allowTearing = !g_videoConfig.vsync;
    if (const char* pref = std::getenv("SCR_VK_DEVICE"))
        vopt.preferDevice = pref;
    else if (!g_config.gpuAdapter.empty() && g_config.gpuAdapter.rfind("luid:", 0) != 0)
        vopt.preferDevice = g_config.gpuAdapter;
    if (const char* v = std::getenv("SCR_VK_VALIDATION"))
        if (v[0] && v[0] != '0') vopt.enableValidation = true;
    std::string err;
    if (!Vk_Init(vopt, err))
        FATAL("renderer=vulkan: Vk_Init failed: {}", err);
    VkGxInitOptions gopt{};
    gopt.efbScale = g_videoConfig.internalScale;
    if (!VkGx_Init(gopt, err))
        FATAL("renderer=vulkan: VkGx_Init failed: {}", err);
    s_scale = g_videoConfig.internalScale;
    Overlay_InitVulkan(Window_Handle());
    if (g_config.texturePack) HiRes_Init(g_config.texturePackDir);
    g_asyncShaders = g_config.asyncShaders;
    s_ready = true;
    {
        // A7w: catch a drawable settle that completed after Vk_Init (Wayland fullscreen).
        std::string syncErr;
        if (!Vk_SyncSwapchainToWindow(syncErr) && !syncErr.empty())
            LOG_WARN("renderer: initial swapchain sync: {}", syncErr);
        int cw = 0, ch = 0;
        Window_ClientSize(cw, ch);
        const VkExtent2D ext = Vk_GetSwapchainExtent();
        LOG_INFO("renderer=vulkan: GX path active on '{}' (overlay={}) window={}x{} swapchain={}x{}",
                 Vk_SelectedDeviceName(), Overlay_Ready() ? "ok" : "off", cw, ch, ext.width, ext.height);
        Window_AuditLog("renderer_init");
    }
}

// ------------------------------------------------------------------ state → MaterialSnapshot (A90/A97)
// A97: BP material/pipeline semantics from NativeBP (not live g_gx.bp decode).
static uint32_t BP(uint32_t r) { return NativeBP::Reg(r); }

static NativeShader::MaterialSnapshot s_cachedSnap{};
static uint64_t s_cachedBpGen = 0;
static uint64_t s_cachedXfRegGen = 0;
static uint32_t s_cachedSnapComponents = 0xFFFFFFFFu;
static int s_matReuseEnabled = -1; // SCR_A102_MAT_REUSE default ON (!= '0')
static uint64_t s_matSnapReuseHits = 0;
static uint64_t s_matSnapRebuilds = 0;
static uint64_t s_matSnapReuseNs = 0;
static uint64_t s_matSnapBuildNs = 0;
static uint32_t PixelFormat() { return NativeBP::PixelFormat(); }

static bool MatReuseEnabled()
{
    if (s_matReuseEnabled < 0)
    {
        const char* e = std::getenv("SCR_A102_MAT_REUSE");
        s_matReuseEnabled = !(e && e[0] == '0') ? 1 : 0;
        if (s_matReuseEnabled)
            LOG_INFO("A102: SCR_A102_MAT_REUSE=1 (default) — MaterialSnapshot reuse on BP+XF-reg gen match");
    }
    return s_matReuseEnabled != 0;
}

void Render_InvalidateMaterialSnapCache()
{
    s_cachedSnap.sealed = 0;
    s_cachedBpGen = 0;
    s_cachedXfRegGen = 0;
    s_cachedSnapComponents = 0xFFFFFFFFu;
}

void Render_LogMatSnapStats(const char* tag)
{
    LOG_INFO("A102-{}: matReuse={} matRebuild={} hitRate={:.1f}% reuseMs={:.1f} buildMs={:.1f} "
             "bpGen={} xfRegGen={} components={:x} sealed={}",
             tag ? tag : "stats", s_matSnapReuseHits, s_matSnapRebuilds,
             (s_matSnapReuseHits + s_matSnapRebuilds)
                 ? (100.0 * (double)s_matSnapReuseHits /
                    (double)(s_matSnapReuseHits + s_matSnapRebuilds))
                 : 0.0,
             s_matSnapReuseNs / 1e6, s_matSnapBuildNs / 1e6, s_cachedBpGen, s_cachedXfRegGen,
             s_cachedSnapComponents, (unsigned)s_cachedSnap.sealed);
}

void Render_LogA104CopyStats(const char* tag)
{
    LOG_INFO("A104-copy-{}: xfb={} tex={} clear={} xfbMs={:.1f} texMs={:.1f} hashMs={:.1f} clearMs={:.1f}",
             tag ? tag : "stats", s_a104CopyStats.xfbCalls, s_a104CopyStats.texCalls,
             s_a104CopyStats.clearCalls, s_a104CopyStats.xfbNs / 1e6, s_a104CopyStats.texNs / 1e6,
             s_a104CopyStats.hashNs / 1e6, s_a104CopyStats.clearNs / 1e6);
    LOG_INFO("A106-copy-{}: hashSkip={} hashCompute={} hashSkipPct={:.1f}%",
             tag ? tag : "stats", s_a104CopyStats.hashSkip, s_a104CopyStats.hashCompute,
             (s_a104CopyStats.hashSkip + s_a104CopyStats.hashCompute)
                 ? (100.0 * (double)s_a104CopyStats.hashSkip /
                    (double)(s_a104CopyStats.hashSkip + s_a104CopyStats.hashCompute))
                 : 0.0);
}

// A90/A97: sealed MaterialSnapshot at Flush — BP fields from NativeBP write-time
// semantics; XF from NativeTransform. No live g_gx.bp decode on the normal path.
// A102: reuse when NativeBP::Generation + NativeTransform::RegGeneration + components
// match. Dependencies covered: all FillMaterialBpFields inputs (via NativeBP gen),
// XF dualTex/texMtx/postMtx/chan regs (via RegGeneration), and batch components.
// Texture binds are outside MaterialSnapshot (resolved after capture). Env diagnostic
// overlays (SCR_A4I_NO_*) are session-constant. Snapshot is value-copied into the batch.
static void CaptureMaterialSnapshot(NativeShader::MaterialSnapshot& snap)
{
    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    const uint64_t bpGen = NativeBP::MaterialGeneration();
    const uint64_t xfRegGen = NativeTransform::RegGeneration();
    if (MatReuseEnabled() && s_cachedSnap.sealed && bpGen == s_cachedBpGen &&
        xfRegGen == s_cachedXfRegGen && s_batchComponents == s_cachedSnapComponents)
    {
        snap = s_cachedSnap; // value copy — draw isolation
        ++s_matSnapReuseHits;
        s_matSnapReuseNs +=
            (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
        GxDefer_NoteVsKeyBuilt(s_batchComponents);
        GxDefer_NotePsKeyBuilt();
        return;
    }

    memset(&snap, 0, sizeof(snap));
    snap.schemaVersion = 1;

    snap.components = s_batchComponents;
    // A97: TEV / GEN_MODE / alpha / fog / pixel from NativeBP semantic store.
    NativeBP::FillMaterialBpFields(snap);
    // A94: material XF regs from NativeTransform (not live g_gx.xfregs).
    snap.dualTex = NativeTransform::Reg(XF_DUALTEX) & 1;
    for (uint32_t i = 0; i < snap.numTexGens && i < 8; i++)
    {
        snap.texMtxInfo[i] = NativeTransform::Reg(XF_TEXMTXINFO + i) & 0x3FFFE;
        if (snap.dualTex) snap.postMtxInfo[i] = NativeTransform::Reg(XF_POSTMTXINFO + i) & 0x13F;
    }
    snap.chan[0] = NativeTransform::Reg(XF_COLOR0CNTRL) & 0x7FFF;
    snap.chan[1] = NativeTransform::Reg(XF_COLOR1CNTRL) & 0x7FFF;
    snap.chan[2] = NativeTransform::Reg(XF_ALPHA0CNTRL) & 0x7FFF;
    snap.chan[3] = NativeTransform::Reg(XF_ALPHA1CNTRL) & 0x7FFF;
    for (int c = 0; c < 4; c++)
        if (!(snap.chan[c] & 2)) snap.chan[c] &= 0x41;

    {
        static int s_noA = -1;
        if (s_noA < 0)
        {
            const char* e = std::getenv("SCR_A4I_NO_ALPHA_TEST");
            s_noA = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (s_noA) snap.alphaFunc = 7 | (7 << 3) | (0 << 6);
    }
    {
        static int s_noFog = -1;
        if (s_noFog < 0)
        {
            const char* e = std::getenv("SCR_A4I_NO_FOG");
            s_noFog = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (s_noFog) snap.fogType = 0;
    }
    {
        extern uint32_t g_framesPresented;
        static int s_fogStats = -1;
        static uint64_t s_fogHist[32]{};
        static uint64_t s_fogDraws = 0;
        static uint32_t s_lastLogFrame = 0;
        if (s_fogStats < 0)
        {
            const char* e = std::getenv("SCR_A4K_FOG_STATS");
            s_fogStats = (e && e[0] && e[0] != '0') ? 1 : 0;
            if (s_fogStats) LOG_INFO("A4k-fog: stats enabled (SCR_A4K_FOG_STATS)");
        }
        if (s_fogStats)
        {
            s_fogHist[snap.fogType & 31]++;
            s_fogDraws++;
            if (g_framesPresented >= 1800 && g_framesPresented != s_lastLogFrame &&
                (g_framesPresented % 300) == 0)
            {
                s_lastLogFrame = g_framesPresented;
                int top[4] = { -1, -1, -1, -1 };
                for (int t = 0; t < 32; t++)
                {
                    for (int r = 0; r < 4; r++)
                    {
                        if (top[r] < 0 || s_fogHist[t] > s_fogHist[top[r]])
                        {
                            for (int s = 3; s > r; s--) top[s] = top[s - 1];
                            top[r] = t;
                            break;
                        }
                    }
                }
                LOG_INFO("A4k-fog f={} draws={} top=[{:02x}:{} {:02x}:{} {:02x}:{} {:02x}:{}] "
                         "(low3=fsel,bit3=proj,bit4=range)",
                         g_framesPresented, s_fogDraws,
                         top[0] < 0 ? 0 : top[0], top[0] < 0 ? 0ull : s_fogHist[top[0]],
                         top[1] < 0 ? 0 : top[1], top[1] < 0 ? 0ull : s_fogHist[top[1]],
                         top[2] < 0 ? 0 : top[2], top[2] < 0 ? 0ull : s_fogHist[top[2]],
                         top[3] < 0 ? 0 : top[3], top[3] < 0 ? 0ull : s_fogHist[top[3]]);
            }
        }
    }
    snap.sealed = 1;

    s_cachedSnap = snap;
    s_cachedBpGen = bpGen;
    s_cachedXfRegGen = xfRegGen;
    s_cachedSnapComponents = s_batchComponents;
    ++s_matSnapRebuilds;
    s_matSnapBuildNs +=
        (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - t0).count();
    GxDefer_NoteVsKeyBuilt(s_batchComponents);
    GxDefer_NotePsKeyBuilt();
}

void Renderer_ResetSamplers()
{
    if (VkGx_IsActive())
        VkGx_ResetSamplers();
}

int Renderer_PrecompileShaders(const std::string&)
{
    LOG_INFO("A7v: HLSL precompile removed (Vulkan SPIR-V cache only)");
    return 0;
}

static void FillVSConstants(VSConstants& c, float* flipX, float* flipY)
{
    memset(&c, 0, sizeof(c));
    // A94: projection / materials from NativeTransform register store.
    const uint32_t* p = NativeTransform::RegWordMem() + XF_PROJECTION;
    float p0 = AsFloat(p[0]), p1 = AsFloat(p[1]), p2 = AsFloat(p[2]), p3 = AsFloat(p[3]), p4 = AsFloat(p[4]), p5 = AsFloat(p[5]);
    if (p[6] == 0)   // perspective
    {
        float m[4][4] = { { p0, 0, p1, 0 }, { 0, p2, p3, 0 }, { 0, 0, p4, p5 }, { 0, 0, -1, 0 } };
        memcpy(c.proj, m, sizeof(m));
    }
    else
    {
        float m[4][4] = { { p0, 0, 0, p1 }, { 0, p2, 0, p3 }, { 0, 0, p4, p5 }, { 0, 0, 0, 1 } };
        memcpy(c.proj, m, sizeof(m));
    }
    float zRange = XFFloat(0x1000 + XF_VIEWPORT + 2);
    float farZ = XFFloat(0x1000 + XF_VIEWPORT + 5);
    c.depth[0] = farZ / 16777216.0f;
    c.depth[1] = zRange / 16777216.0f;
    c.depth[2] = *flipX;
    c.depth[3] = *flipY;
    auto col = [](uint32_t v, int32_t* o) { o[0] = v >> 24; o[1] = (v >> 16) & 0xFF; o[2] = (v >> 8) & 0xFF; o[3] = v & 0xFF; };
    col(NativeTransform::Reg(XF_AMBIENT0), c.materials[0]);
    col(NativeTransform::Reg(XF_AMBIENT1), c.materials[1]);
    col(NativeTransform::Reg(XF_MATERIAL0), c.materials[2]);
    col(NativeTransform::Reg(XF_MATERIAL1), c.materials[3]);
}

static void FillPSConstants(PSConstants& c, const uint32_t* texW, const uint32_t* texH)
{
    memset(&c, 0, sizeof(c));
    for (int i = 0; i < 4; i++)
    {
        uint32_t lo = BP(0xE0 + 2 * i), hi = BP(0xE1 + 2 * i);
        auto s11 = [](uint32_t v) { return (int32_t)(v << 21) >> 21; };
        c.colors[i][0] = s11(lo & 0x7FF);
        c.colors[i][3] = s11((lo >> 12) & 0x7FF);
        c.colors[i][2] = s11(hi & 0x7FF);
        c.colors[i][1] = s11((hi >> 12) & 0x7FF);
    }
    extern int32_t g_tevKonst[4][4];
    memcpy(c.konst, g_tevKonst, sizeof(c.konst));
    uint32_t af = BP(0xF3);
    c.alphaRef[0] = af & 0xFF;
    c.alphaRef[1] = (af >> 8) & 0xFF;
    c.alphaRef[2] = BP(0x42) & 0xFF;
    for (int i = 0; i < 8; i++)
    {
        c.texDim[i][0] = texW[i];
        c.texDim[i][1] = texH[i];
    }
    for (int i = 0; i < 4; i++)
    {
        uint32_t ss = BP(0x25 + (i >> 1));
        uint32_t v = (i & 1) ? (ss >> 8) : ss;
        c.indTexScale[i][0] = v & 15;
        c.indTexScale[i][1] = (v >> 4) & 15;
    }
    for (int m = 0; m < 3; m++)
    {
        uint32_t ra = BP(0x06 + 3 * m), rb = BP(0x07 + 3 * m), rc = BP(0x08 + 3 * m);
        auto s11 = [](uint32_t v) { return (int32_t)(v << 21) >> 21; };
        int32_t ma = s11(ra & 0x7FF), mb = s11((ra >> 11) & 0x7FF);
        int32_t mc = s11(rb & 0x7FF), md = s11((rb >> 11) & 0x7FF);
        int32_t me = s11(rc & 0x7FF), mf = s11((rc >> 11) & 0x7FF);
        int32_t scale = (int32_t)(((ra >> 22) & 3) | (((rb >> 22) & 3) << 2) | (((rc >> 22) & 3) << 4)) - 17;
        // rows: [ma mc me], [mb md mf]
        c.indTexMtx[2 * m][0] = ma; c.indTexMtx[2 * m][1] = mc; c.indTexMtx[2 * m][2] = me; c.indTexMtx[2 * m][3] = -scale;
        c.indTexMtx[2 * m + 1][0] = mb; c.indTexMtx[2 * m + 1][1] = md; c.indTexMtx[2 * m + 1][2] = mf; c.indTexMtx[2 * m + 1][3] = -scale;
    }
    // z texture
    uint32_t ztype = BP(0xF5) & 3;
    static const int32_t zw[3][4] = { { 0, 0, 0, 1 }, { 1, 256, 0, 0 }, { 1, 256, 65536, 0 } };
    // component weights on (r,g,b,a) of the texture: u8 uses alpha? (hardware uses specific channels)
    if (ztype == 0) { c.zBias[0][0] = 0; c.zBias[0][1] = 0; c.zBias[0][2] = 0; c.zBias[0][3] = 1; }
    else if (ztype == 1) { c.zBias[0][0] = 256; c.zBias[0][1] = 0; c.zBias[0][2] = 0; c.zBias[0][3] = 1; }
    else { c.zBias[0][0] = 65536; c.zBias[0][1] = 256; c.zBias[0][2] = 1; c.zBias[0][3] = 0; }
    (void)zw;
    c.zBias[1][3] = BP(0xF4) & 0xFFFFFF;
    // fog
    uint32_t fa = BP(0xEE), fbm = BP(0xEF), fbs = BP(0xF0), fc = BP(0xF1);
    auto fogFloat = [](uint32_t v) {
        // 11-bit mantissa, 8-bit exponent, sign (s e8 m11) in 20 bits
        uint32_t m = v & 0x7FF, e = (v >> 11) & 0xFF, s = (v >> 19) & 1;
        uint32_t bits = (s << 31) | (e << 23) | (m << 12);
        float f;
        memcpy(&f, &bits, 4);
        return f;
    };
    c.fogF[0] = fogFloat(fa);
    c.fogF[1] = fogFloat(fc);
    c.fogI[1] = fbm & 0xFFFFFF;
    c.fogI[3] = fbs & 31;
    uint32_t fcol = BP(0xF2);
    c.fogColor[0] = (fcol >> 16) & 0xFF;
    c.fogColor[1] = (fcol >> 8) & 0xFF;
    c.fogColor[2] = fcol & 0xFF;
    uint32_t rangeBase = BP(0xE8);
    float vpw = 2.0f * XFFloat(0x1000 + XF_VIEWPORT);
    if ((rangeBase >> 10) & 1)
    {
        int center = (int)(rangeBase & 0x3FF) - 342;
        float ssc = vpw != 0.0f ? center / vpw : 0.5f;
        c.fogF[2] = ssc * 2.0f - 1.0f;
        c.fogF[3] = vpw * (float)s_scale;
        for (int i = 0; i < 5; i++)
        {
            uint32_t r = BP(0xE9 + i);
            c.fogRange[(2 * i) / 4][(2 * i) % 4] = (float)((r >> 12) & 0xFFF) / 256.0f * 4.0f;           // LO
            c.fogRange[(2 * i + 1) / 4][(2 * i + 1) % 4] = (float)(r & 0xFFF) / 256.0f * 4.0f;           // HI
        }
    }
    else
    {
        c.fogF[2] = 0.0f;
        c.fogF[3] = 1.0f;
    }
    c.depthParams[0] = XFFloat(0x1000 + XF_VIEWPORT + 5);
    c.depthParams[1] = XFFloat(0x1000 + XF_VIEWPORT + 2);
}

int32_t g_tevKonst[4][4];
uint32_t g_framesPresented = 0;
uint32_t g_captureFrame = 0;     // frame number to log every draw of (0 = off)
static FILE* s_capture = nullptr;
static bool Capturing() { return g_captureFrame && g_framesPresented + 1 == g_captureFrame; }
static void CaptureLog(const std::string& line)
{
    if (!s_capture) s_capture = fopen("capture.txt", "w");
    if (s_capture) { fputs(line.c_str(), s_capture); fputc(10, s_capture); fflush(s_capture); }
}

static void Flush();

// A7v stubs — D3D11 scratch/mid/compare/present helpers retired
void Render_SetReplayIsolation(bool on) { s_replayIsolation = on; }
bool Render_ReplayIsolationActive() { return s_replayIsolation; }
void Render_ForceXfDirty()
{
    s_xfDirty = true;
    s_xfDirtyBegin = 0;
    s_xfDirtyEnd = 0;
    s_xfGeneration++;
}
void Render_MidProfReset()
{
    s_midFlushNs = s_midXfUploadNs = s_midDrawDecodeNs = s_midFlushPrepNs = 0;
    s_midFlushCount = s_midDrawCount = s_midDrawIndexed = 0;
}
void Render_MidProfGet(uint64_t* flushNs, uint64_t* xfUploadNs, uint64_t* drawDecodeNs,
                       uint64_t* flushCount, uint64_t* drawCount, uint64_t* drawIndexed)
{
    if (flushNs) *flushNs = s_midFlushNs;
    if (xfUploadNs) *xfUploadNs = s_midXfUploadNs;
    if (drawDecodeNs) *drawDecodeNs = s_midDrawDecodeNs;
    if (flushCount) *flushCount = s_midFlushCount;
    if (drawCount) *drawCount = s_midDrawCount;
    if (drawIndexed) *drawIndexed = s_midDrawIndexed;
}
void Render_MidProfGetPrep(uint64_t* flushPrepNs)
{
    if (flushPrepNs) *flushPrepNs = s_midFlushPrepNs;
}
void Render_SubmitProfReset() { s_submit = {}; }
void Render_SubmitProfGet(RenderSubmitProf* out) { if (out) *out = s_submit; }
void Render_FrameProfGet(uint64_t* flushNs, uint64_t* xfUploadNs, uint64_t* flushPrepNs,
                         uint64_t* flushCount, uint64_t* drawIndexed, bool clear)
{
    if (flushNs) *flushNs = s_frameFlushNs;
    if (xfUploadNs) *xfUploadNs = s_frameXfUploadNs;
    if (flushPrepNs) *flushPrepNs = s_frameFlushPrepNs;
    if (flushCount) *flushCount = s_frameFlushCount;
    if (drawIndexed) *drawIndexed = s_frameDrawIndexed;
    if (clear)
        s_frameFlushNs = s_frameXfUploadNs = s_frameFlushPrepNs = s_frameFlushCount = s_frameDrawIndexed = 0;
}
void Render_MidGpuTimingBegin() {}
void Render_MidGpuTimingEnd() {}
uint64_t Render_MidGpuNsLast() { return 0; }
void Render_ResetHostDrawState()
{
    Flush();
    s_xfDirty = true;
    s_xfDirtyBegin = 0;
    s_xfDirtyEnd = 0;
    InvalidateHostBindCache();
    Render_InvalidateMaterialSnapCache();
}
uint8_t* Render_TmemPtr() { return s_tmem; }
size_t Render_TmemSize() { return sizeof(s_tmem); }
int Render_EfbIncomingCapture(uint32_t*, uint32_t*, uint32_t*, uint32_t*, bool) { return -1; }
void Render_EfbIncomingAddRef(int) {}
void Render_EfbIncomingRelease(int) {}
bool Render_EfbIncomingValid(int) { return false; }
uint32_t Render_EfbIncomingColorHash(int) { return 0; }
uint32_t Render_EfbIncomingDepthHash(int) { return 0; }
bool Render_ScratchBeginFromIncoming(int, uint32_t*, uint32_t*) { return false; }
bool Render_ScratchBeginFromIncomingEx(int, bool, uint32_t*, uint32_t*) { return false; }
void Render_ScratchDropEfbCopies() {}
uint32_t Render_ScratchEfbCopyCount() { return 0; }
bool Render_ScratchHasEfbCopy(uint32_t) { return false; }
uint64_t Render_ScratchEfbCopyGen(uint32_t) { return 0; }
uint32_t Render_HashLiveEfbCopy(uint32_t) { return 0; }
uint32_t Render_HashScratchEfbCopy(uint32_t) { return 0; }
void Render_SetScratchSkipEfbTexCopy(bool skip) { s_scratchSkipEfbTexCopy = skip; }
bool Render_ScratchSkipEfbTexCopy() { return s_scratchSkipEfbTexCopy; }
bool Render_ScratchBeginCleared(uint32_t*, uint32_t*) { return false; }
uint32_t Render_ScratchEndHash() { s_replayIsolation = false; return 0; }
uint32_t Render_ScratchEndDepthHash() { return 0; }
uint32_t Render_HashScratchColor() { return 0; }
uint32_t Render_HashScratchDepth() { return 0; }
uint32_t Render_HashLiveEfb() { return 0; }
uint32_t Render_HashLiveDepth() { return 0; }
uint32_t Render_HashScratchBlack() { return 0; }
bool Render_PresentScratchUniqueMid(uint32_t*) { return false; }
uint64_t Render_UniqueMidPresentTotal() { return 0; }
bool Render_A3uCapturePrePlayer(int) { return false; }
bool Render_A3uBeginScratchFromBg(int, uint32_t*, uint32_t*) { return false; }
bool Render_CompareLiveVsScratch(RenderEfbCompare&, bool) { return false; }
int Render_CompareBeginAsync(bool) { return 0; }
bool Render_ComparePoll(int, RenderEfbCompare&, bool*) { return false; }
void Render_CompareCancel(int) {}
uint32_t Render_CompareQueueDepth() { return 0; }

static void ClearVertexAccum()
{
    s_verts.clear();
    s_indices.clear();
    if (s_vkPackedAccum || NativeRender_GeomPendingActive())
        NativeRender_GeomAbandonPending();
    s_vkPackedAccum = false;
}

int g_dbgNoDepth = 0, g_dbgNoCull = 0;

static uint32_t TexReg(int map, uint32_t base03, uint32_t base47)
{
    return map < 4 ? BP(base03 + map) : BP(base47 + (map - 4));
}

static uint32_t s_drawCalls = 0;

static bool FlushVulkan()
{
    if (!VkGx_IsActive()) return false;
    if (s_indices.empty())
    {
        ClearVertexAccum();
        return true;
    }
    uint32_t cull = (BP(0x00) >> 14) & 3;
    if (cull == 3 && s_topo == Topo::Tri)
    {
        GfxNative_NoteFlushDetail(0, 0, 0, 0, 0, 0, true);
        ClearVertexAccum();
        return true;
    }

    const uint64_t tBody0 = GfxNative_ProfEnabled() ? Platform_PerfCounter() : 0;
    const uint64_t freq = tBody0 ? Platform_PerfFrequency() : 0;
    auto nsSince = [&](uint64_t t) -> uint64_t {
        if (!freq || !t) return 0;
        return (Platform_PerfCounter() - t) * 1000000000ull / freq;
    };
    uint64_t texDecodeNs = 0, texDecodeSkip = 0, texDecodeMaps = 0;

    float wd = XFFloat(0x1000 + XF_VIEWPORT + 0);
    float ht = XFFloat(0x1000 + XF_VIEWPORT + 1);
    float xOrig = XFFloat(0x1000 + XF_VIEWPORT + 3);
    float yOrig = XFFloat(0x1000 + XF_VIEWPORT + 4);
    uint32_t so = BP(0x59);
    float xoff = (float)((so & 0x3FF) * 2);
    float yoff = (float)(((so >> 10) & 0x3FF) * 2);
    float vx = xOrig - wd - xoff;
    float vy = yOrig + ht - yoff;
    float vw = 2.0f * wd;
    float vh = -2.0f * ht;
    float flipX = 1.0f, flipY = 1.0f;
    if (vw < 0) { vx += vw; vw = -vw; flipX = -1.0f; }
    if (vh < 0) { vy += vh; vh = -vh; flipY = -1.0f; }

    uint32_t tl = BP(0x20), br = BP(0x21);
    int sx0 = (int)((tl >> 12) & 0x7FF) - (int)xoff, sy0 = (int)(tl & 0x7FF) - (int)yoff;
    int sx1 = (int)((br >> 12) & 0x7FF) - (int)xoff + 1, sy1 = (int)(br & 0x7FF) - (int)yoff + 1;
    int scL = std::max(0, sx0) * s_scale, scT = std::max(0, sy0) * s_scale;
    int scR = std::min(EFB_W, sx1) * s_scale, scB = std::min(EFB_H, sy1) * s_scale;

    GfxDrawBatch batch{};
    batch.topo = s_topo == Topo::Line ? GfxTopo::LineList : s_topo == Topo::Point ? GfxTopo::PointList : GfxTopo::TriList;
    // GX cull 1 = back, 2 = front
    const uint32_t cullKey = (s_topo == Topo::Tri && !g_dbgNoCull) ? cull : 0;
    batch.cull = GfxCullFromGx(cullKey);
    batch.viewport = { vx * s_scale, vy * s_scale, vw * s_scale, vh * s_scale, 0.0f, 1.0f };
    batch.scissor = { scL, scT, std::max(0, scR - scL), std::max(0, scB - scT) };
    if (s_vkPackedAccum && NativeRender_GeomPendingActive())
    {
        // A7i: verts already live in the pending A7b write slot.
        batch.verts = NativeRender_GeomPendingVerts();
        batch.vertCount = NativeRender_GeomPendingVertCount();
        batch.vertStride = NativeRender_GeomPendingLayout() ? NativeRender_GeomPendingLayout()->stride : 0;
        batch.nativeVertexLayout = NativeRender_GeomPendingLayout();
    }
    else
    {
        batch.verts = s_verts.data();
        batch.vertCount = (uint32_t)s_verts.size();
        batch.vertStride = (uint32_t)sizeof(HostVertex); // A7h pack path
    }
    batch.indices = s_indices.data();
    batch.indexCount = (uint32_t)s_indices.size();
    // A86: draw XF from authoritative NativeTransform (never mutable g_gx on hot path).
    // SCR_A86_NATIVE_TRANSFORM=0 restores legacy pointer for A/B.
    {
        static int s_a86Logged = 0;
        if (NativeTransform::Enabled())
        {
            batch.xfmem = NativeTransform::FloatMem();
            NativeTransform::Live().stats.drawBindNative++;
            if (!s_a86Logged)
            {
                LOG_INFO("A86: NATIVE_TRANSFORM=1 (default) — Flush XF from NativeTransform::FloatMem");
                s_a86Logged = 1;
            }
        }
        else
        {
            batch.xfmem = reinterpret_cast<const float*>(g_gx.xfmem);
            NativeTransform::Live().stats.drawBindLegacy++;
            if (!s_a86Logged)
            {
                LOG_INFO("A86: NATIVE_TRANSFORM=0 — Flush XF from g_gx.xfmem (legacy)");
                s_a86Logged = 1;
            }
        }
    }
    // A4n: D3D uploads 0x680 floats; Vulkan previously copied 0x1000 (xfregs live elsewhere).
    // SCR_A4N_XF_FULL=1 restores the A4m 0x1000 payload for A/B byte comparisons.
    {
        static int s_xfFull = -1;
        if (s_xfFull < 0)
        {
            const char* e = std::getenv("SCR_A4N_XF_FULL");
            s_xfFull = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        batch.xfFloatCount = s_xfFull ? 0x1000u : 0x680u;
    }
    batch.xfDirty = s_xfDirty;
    batch.xfDirtyBegin = s_xfDirtyBegin;
    batch.xfDirtyEnd = s_xfDirtyEnd;
    batch.xfGeneration = s_xfGeneration;

    uint32_t usedMaps = 0;
    uint32_t texW[8] = { 1, 1, 1, 1, 1, 1, 1, 1 }, texH[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
    const uint32_t bm = NativeBP::Cmode0();
    batch.pixelFormat = (uint8_t)NativeBP::PixelFormat();
    bool a140PrepHit = false;
    bool a160TexPartial = false; // reuse mat/pipe; rebuild tex maps only
    bool a188TexReuse = false;   // A188: gens frozen — reuse tex only; rebuild mat/pipe live

    // A140: reuse last Flush prep when material/pipe/tex gens + scissor/offset BP match.
    // A160 (default): do not require XF mem gen — matrix churn is common; always FillVS after hit.
    // A195: also do not require xfRegGen — ambient/material XF lands in FillVS, not materialSnap.
    // Requiring xfRegGen was a Vulkan-only full-prep miss tax DX11 never paid.
    // TEV 0xE0–0xE7 do not bump NativeBP material gen — FillPSConstants still runs below.
    // Tex sticky requires VkGx_TexCacheValid for each RAM map (EFB maps force tex rebuild).
    // A188: NativeBP mat/pipe gens frozen — skip gen compare; reuse tex binds only and rebuild
    // mat/pipe/keys from live BP (stale snap reuse would be incorrect).
    const uint64_t liveXfRegGen = NativeTransform::RegGeneration();
    const bool a160Flush = GfxNative_NestedFlushOptEnabled();
    const bool a188 = GfxNative_BpGenSkipEnabled();
    if (GfxNative_NestedCpuOptEnabled() && s_a140FlushSticky.valid && !g_dbgNoDepth &&
        (a188 || s_a140FlushSticky.matGen == NativeBP::MaterialGeneration()) &&
        (a188 || s_a140FlushSticky.pipeGen == NativeBP::PipelineGeneration()) &&
        s_a140FlushSticky.bp20 == tl && s_a140FlushSticky.bp21 == br && s_a140FlushSticky.bp59 == so &&
        s_a140FlushSticky.components == s_batchComponents && s_a140FlushSticky.cullKey == cullKey &&
        (GfxNative_A195Enabled() || !a160Flush || s_a140FlushSticky.xfRegGen == liveXfRegGen) &&
        (!a160Flush ? s_a140FlushSticky.xfGen == s_xfGeneration : true))
    {
        const bool texGenMatch = s_a140FlushSticky.texGen == s_a140TexGen;
        bool texOk = texGenMatch;
        if (texGenMatch)
        {
            for (int m = 0; m < 8; m++)
            {
                if (!(s_a140FlushSticky.usedMaps & (1u << m))) continue;
                const GfxTexBind& t = s_a140FlushSticky.tex[m];
                if (!t.use) continue;
                if (t.efbCopyAddr)
                {
                    texOk = false;
                    break;
                }
                if (!VkGx_TexCacheValid(t.key, t.contentHash))
                {
                    texOk = false;
                    break;
                }
            }
        }
        if (texOk && a188)
        {
            // Tex reuse only — mat/pipe rebuilt below from live BP.
            usedMaps = s_a140FlushSticky.usedMaps;
            batch.usedMaps = usedMaps;
            std::memcpy(batch.tex, s_a140FlushSticky.tex, sizeof(batch.tex));
            std::memcpy(texW, s_a140FlushSticky.texW, sizeof(texW));
            std::memcpy(texH, s_a140FlushSticky.texH, sizeof(texH));
            a188TexReuse = true;
            GfxNative_NoteA140FlushPrepHit();
            if (a160Flush) GfxNative_NoteA160FlushPrepFull();
        }
        else if (texOk)
        {
            // Keep live viewport/scissor/flip from XF+BP above; A160 always refills VS below.
            if (!a160Flush)
            {
                batch.viewport = s_a140FlushSticky.viewport;
                batch.scissor = s_a140FlushSticky.scissor;
                batch.vs = s_a140FlushSticky.vs;
                flipX = s_a140FlushSticky.flipX;
                flipY = s_a140FlushSticky.flipY;
            }
            batch.pipelineSnap = s_a140FlushSticky.pipelineSnap;
            batch.materialSnap = s_a140FlushSticky.materialSnap;
            batch.vsKey = s_a140FlushSticky.vsKey;
            batch.psKey = s_a140FlushSticky.psKey;
            batch.hasShaderKeys = s_a140FlushSticky.hasShaderKeys;
            usedMaps = s_a140FlushSticky.usedMaps;
            batch.usedMaps = usedMaps;
            std::memcpy(batch.tex, s_a140FlushSticky.tex, sizeof(batch.tex));
            std::memcpy(texW, s_a140FlushSticky.texW, sizeof(texW));
            std::memcpy(texH, s_a140FlushSticky.texH, sizeof(texH));
            batch.depthTest = batch.pipelineSnap.depthTest != 0;
            batch.depthWrite = batch.pipelineSnap.depthWrite != 0;
            batch.depthCompare = static_cast<uint8_t>(batch.pipelineSnap.depthCompare);
            batch.blendEnable = batch.pipelineSnap.blendEnable != 0;
            batch.blendMode = (uint16_t)(bm & 0xFFFF);
            batch.colorWriteMask = batch.pipelineSnap.colorWriteMask;
            a140PrepHit = true;
            GfxNative_NoteA140FlushPrepHit();
            if (a160Flush) GfxNative_NoteA160FlushPrepFull();
        }
        else if (a160Flush && !a188)
        {
            // Tex gen churn or cache/EFB miss: keep sealed mat/pipe/keys; rebuild tex maps.
            batch.pipelineSnap = s_a140FlushSticky.pipelineSnap;
            batch.materialSnap = s_a140FlushSticky.materialSnap;
            batch.vsKey = s_a140FlushSticky.vsKey;
            batch.psKey = s_a140FlushSticky.psKey;
            batch.hasShaderKeys = s_a140FlushSticky.hasShaderKeys;
            usedMaps = s_a140FlushSticky.usedMaps;
            batch.usedMaps = usedMaps;
            batch.depthTest = batch.pipelineSnap.depthTest != 0;
            batch.depthWrite = batch.pipelineSnap.depthWrite != 0;
            batch.depthCompare = static_cast<uint8_t>(batch.pipelineSnap.depthCompare);
            batch.blendEnable = batch.pipelineSnap.blendEnable != 0;
            batch.blendMode = (uint16_t)(bm & 0xFFFF);
            batch.colorWriteMask = batch.pipelineSnap.colorWriteMask;
            a160TexPartial = true;
            GfxNative_NoteA160FlushPrepTexPartial();
        }
    }

    if (!a140PrepHit)
    {
        if (GfxNative_NestedCpuOptEnabled() && !a160TexPartial && !a188TexReuse)
            GfxNative_NoteA140FlushPrepMiss();
        if (a160Flush && !a160TexPartial && !a188TexReuse && GfxNative_NestedCpuOptEnabled())
            GfxNative_NoteA160FlushPrepMiss();
        FillVSConstants(batch.vs, &flipX, &flipY);

    if (!a160TexPartial)
    {
    uint32_t zm = NativeBP::ZMode() & 0x1F;
    if (g_dbgNoDepth) zm &= ~1u;
    // A91/A97: typed pipeline from NativeBP semantic state (no live g_gx.bp decode).
    // A111: reuse last Flush StateSnapshot when PipelineGeneration is unchanged
    // (NativeBP already rebuilds s_live.pipe only on pipeline-semantic BP deltas).
    // A188: gens frozen — always take live PipelineSnap (A111 gen reuse would stale).
    static uint64_t s_flushPipeGen = 0;
    static NativePipeline::StateSnapshot s_flushPipeSnap{};
    static int s_pipeSnapReuse = -1;
    if (s_pipeSnapReuse < 0)
    {
        const char* e = std::getenv("SCR_A111_PIPE_SEAL_REUSE");
        s_pipeSnapReuse = (e && e[0] == '0') ? 0 : 1;
    }
    if (g_dbgNoDepth)
    {
        NativePipeline::CaptureStateSnapshot((uint16_t)(bm & 0xFFFF), (uint8_t)(zm & 0x1F), cullKey,
                                             batch.pixelFormat, batch.pipelineSnap);
        s_flushPipeSnap = batch.pipelineSnap;
        s_flushPipeGen = NativeBP::PipelineGeneration();
    }
    else if (!a188 && s_pipeSnapReuse && s_flushPipeSnap.sealed &&
             NativeBP::PipelineGeneration() == s_flushPipeGen)
    {
        batch.pipelineSnap = s_flushPipeSnap;
        NativeRender_NotePipeSnapGenReuse();
    }
    else
    {
        batch.pipelineSnap = NativeBP::PipelineSnap();
        // Cull early-out at Flush uses the same GEN_MODE bits NativeBP lowered.
        batch.pipelineSnap.cull = NativePipeline::FromGxCullBits(cullKey);
        s_flushPipeSnap = batch.pipelineSnap;
        s_flushPipeGen = NativeBP::PipelineGeneration();
    }
    // Legacy diagnostic fields (packet dumps / older tests) — derived from same capture inputs.
    batch.depthTest = batch.pipelineSnap.depthTest != 0;
    batch.depthWrite = batch.pipelineSnap.depthWrite != 0;
    batch.depthCompare = static_cast<uint8_t>(batch.pipelineSnap.depthCompare);
    batch.blendEnable = batch.pipelineSnap.blendEnable != 0;
    batch.blendMode = (uint16_t)(bm & 0xFFFF);
    batch.colorWriteMask = batch.pipelineSnap.colorWriteMask;
    // A4i probe: force Always depth for far/world-space verts (candidate skydome).
    {
        static int s_farZ = -1;
        if (s_farZ < 0)
        {
            const char* e = std::getenv("SCR_A4I_FAR_DEPTH_ALWAYS");
            s_farZ = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (s_farZ && batch.vertCount && batch.verts)
        {
            // Position is always at offset 0 in HostVertex and packed layouts.
            const float* p = (const float*)batch.verts;
            const float r2 = p[0] * p[0] + p[1] * p[1] + p[2] * p[2];
            if (r2 > 1.0e6f)
            {
                batch.depthTest = true;
                batch.depthCompare = 7; // Always
                batch.depthWrite = false;
                batch.pipelineSnap.depthTest = 1;
                batch.pipelineSnap.depthCompare = NativePipeline::CompareOp::Always;
                batch.pipelineSnap.depthWrite = 0;
            }
        }
    }

    // A90: direct MaterialSnapshot capture (no BuildVSKey/BuildPSKey on normal path).
    CaptureMaterialSnapshot(batch.materialSnap);
    // Legacy packet keys for diagnostic fallback / A87 tests — derived from snapshot.
    NativeShader::GxKeysFromSnapshot(batch.materialSnap, batch.vsKey, batch.psKey);
    batch.hasShaderKeys = true;

    for (uint32_t st = 0; st < batch.materialSnap.numTevStages; st++)
    {
        uint32_t ord = (batch.materialSnap.tevOrder[st / 2] >> ((st & 1) * 12)) & 0xFFF;
        if ((ord >> 6) & 1) usedMaps |= 1u << (ord & 7);
    }
    for (uint32_t is = 0; is < batch.materialSnap.numIndStages; is++)
        usedMaps |= 1u << ((batch.materialSnap.indOrder >> (6 * is)) & 7);
    if (batch.materialSnap.psNumTexGens == 0) usedMaps = 0;
    batch.usedMaps = usedMaps;
    // A188 tex reuse only valid while TEV still references the same maps.
    if (a188TexReuse && usedMaps != s_a140FlushSticky.usedMaps)
        a188TexReuse = false;
    } // !a160TexPartial — mat/pipe already sealed from sticky

    for (int m = 0; !a188TexReuse && m < 8; m++)
    {
        if (!(usedMaps & (1u << m))) continue;
        uint32_t img0 = TexReg(m, 0x88, 0xA8);
        uint32_t img3 = TexReg(m, 0x94, 0xB4);
        uint32_t mode0 = TexReg(m, 0x80, 0xA0);
        uint32_t mode1 = TexReg(m, 0x84, 0xA4);
        uint32_t tlutReg = TexReg(m, 0x98, 0xB8);
        uint32_t w = (img0 & 0x3FF) + 1;
        uint32_t h = ((img0 >> 10) & 0x3FF) + 1;
        uint32_t fmt = (img0 >> 20) & 15;
        uint32_t addr = (img3 & 0x00FFFFFF) << 5;

        // Prefer live Vulkan EFB-copy texture at this guest address (A4f/A4i).
        // Pass s_frame so stale copies whose guest RAM was overwritten invalidate
        // (D3D GetTexture ramHash parity) — otherwise sky/background CPU textures
        // stay permanently shadowed by an earlier EFB copy at the same EA.
        // SCR_A4I_NO_EFB_TEX=1: force RAM decode (diagnostic for sky voids).
        static int s_a4iNoEfbTex = -1;
        if (s_a4iNoEfbTex < 0)
        {
            const char* e = std::getenv("SCR_A4I_NO_EFB_TEX");
            s_a4iNoEfbTex = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (!s_a4iNoEfbTex)
        {
            // A7m: query cache meta, fingerprint guest dest RAM at this boundary, then
            // look up with a sealed NativeEfbCopyLookup (Vulkan never hashes guest RAM).
            uint32_t metaRamSize = 0, metaFrame = ~0u, ew = 0, eh = 0;
            if (VkGx_QueryEfbCopyMeta(addr, metaRamSize, metaFrame, ew, eh))
            {
                NativeEfbCopyLookup look{};
                look.destKey = addr;
                look.gxFrame = s_frame;
                if (metaFrame != s_frame)
                {
                    if (metaRamSize != 0)
                    {
                        look.ramSize = metaRamSize;
                        look.ramHash = Hash64(PhysPtr(addr), metaRamSize);
                        look.hasRamFingerprint = true;
                    }
                    // else: no stored fingerprint → Lookup will miss (CPU decode path)
                }
                VkImageView ev = VK_NULL_HANDLE;
                if (VkGx_LookupEfbCopy(look, ev, ew, eh) && ev)
                {
                    batch.tex[m].efbCopyAddr = addr;
                    batch.tex[m].use = true;
                    batch.tex[m].w = ew;
                    batch.tex[m].h = eh;
                    batch.tex[m].key = (uint64_t)EfbCopyKey(addr) | (1ull << 63);
                    batch.tex[m].wrapU = (uint8_t)(mode0 & 3);
                    batch.tex[m].wrapV = (uint8_t)((mode0 >> 2) & 3);
                    batch.tex[m].magLinear = (uint8_t)((mode0 >> 4) & 1);
                    uint32_t minF = (mode0 >> 5) & 7;
                    batch.tex[m].minLinear = minF >= 4 ? 1 : 0;
                    // texDim for EFB copies uses scaled texel size (matches D3D path).
                    texW[m] = ew ? ew : 1;
                    texH[m] = eh ? eh : 1;
                    continue;
                }
            }
        }

        if (!w || !h || w > 1024 || h > 1024) continue;
        uint32_t tlutOff = (tlutReg & 0x3FF) << 9;
        uint32_t tlutFmt = (tlutReg >> 10) & 3;
        const uint8_t* pal = s_tmem + (tlutOff & (sizeof(s_tmem) - 1));

        uint32_t maxLod = ((mode1 >> 8) & 0xFF) >> 4;
        uint32_t levels = 1;
        // GX TEX_MODE0 min_filter: 0 near, 1 lin, 2 near_mip_near, 3 lin_mip_near,
        // 4 near_mip_lin, 5 lin_mip_lin.
        uint32_t minF = (mode0 >> 5) & 7;
        if (minF >= 2 && maxLod > 0)
        {
            uint32_t lw = w, lh = h;
            while (levels <= maxLod && (lw > 1 || lh > 1))
            {
                lw = std::max(1u, lw / 2);
                lh = std::max(1u, lh / 2);
                levels++;
            }
        }
        levels = std::min(levels, 16u);

        // Guest may have overwritten an EFB-copy destination with a CPU texture.
        VkGx_InvalidateEfbCopy(addr);

        // A5q: match D3D GetTexture identity (isCI bit, not map index). Map index in the
        // key forced duplicate entries and still could not detect guest RAM overwrites.
        const bool isCI = fmt == TF_C4 || fmt == TF_C8 || fmt == TF_C14X2;
        const uint64_t key = (uint64_t)addr | ((uint64_t)fmt << 32) | ((uint64_t)w << 36) |
                             ((uint64_t)h << 47) | ((uint64_t)(levels > 1) << 58) | ((uint64_t)isCI << 59);

        // Content fingerprint before decode (D3D dataHash + TLUT). Required for safe cache hits.
        uint32_t totalBytes = 0;
        {
            uint32_t lw = w, lh = h;
            for (uint32_t lv = 0; lv < levels; lv++)
            {
                totalBytes += GXTex_Size(fmt, lw, lh);
                lw = std::max(1u, lw / 2);
                lh = std::max(1u, lh / 2);
            }
        }
        const uint8_t* src = PhysPtr(addr);
        uint64_t contentHash = Hash64(src, totalBytes);
        if (isCI)
        {
            const uint32_t palSize = fmt == TF_C4 ? 32u : fmt == TF_C8 ? 512u : 0x8000u;
            const uint32_t tOff = tlutOff & (sizeof(s_tmem) - 1);
            contentHash = Hash64(pal, std::min<uint32_t>(palSize, (uint32_t)sizeof(s_tmem) - tOff), contentHash) ^
                          tlutFmt;
        }

        batch.tex[m].w = w;
        batch.tex[m].h = h;
        batch.tex[m].levels = levels;
        batch.tex[m].mipFilter = (minF == 4 || minF == 5) ? 1 : 0;
        batch.tex[m].minLod = 0.0f;
        batch.tex[m].maxLod = levels > 1 ? (float)(levels - 1) : 0.0f;
        batch.tex[m].key = key;
        batch.tex[m].contentHash = contentHash;
        batch.tex[m].use = true;
        batch.tex[m].wrapU = (uint8_t)(mode0 & 3);
        batch.tex[m].wrapV = (uint8_t)((mode0 >> 2) & 3);
        batch.tex[m].magLinear = (uint8_t)((mode0 >> 4) & 1);
        batch.tex[m].minLinear = (minF == 1 || minF == 3 || minF == 5) ? 1 : 0;
        texW[m] = w;
        texH[m] = h;

        // A5k+A5q: skip decode only when Vulkan tex-cache already holds this content hash.
        if (GfxNative_IndexedXfFlushOptEnabled() && VkGx_TexCacheValid(key, contentHash))
        {
            texDecodeSkip++;
            continue;
        }

        // A7n: decode GX texels directly into the A7c shared host pixel cache (no s_vkTexMip
        // scratch copy). Vulkan receives sealed NativeTexture::Upload after Seal.
        NativeTexDecodeTarget dest{};
        if (!NativeRender_PrepareTexDecode(key, contentHash, w, h, levels, isCI, dest))
            continue;

        const uint64_t tDec = freq ? Platform_PerfCounter() : 0;
        if (dest.hit)
        {
            for (uint32_t lv = 0; lv < dest.levels; lv++)
            {
                batch.tex[m].mipRgba[lv] = dest.mip[lv];
                batch.tex[m].mipW[lv] = dest.mipW[lv];
                batch.tex[m].mipH[lv] = dest.mipH[lv];
            }
            batch.tex[m].rgba = dest.mip[0];
            batch.tex[m].nativeUpload = dest.upload;
            texDecodeSkip++; // host-pixel hit; guest bytes not re-decoded
        }
        else
        {
            uint32_t off = 0;
            bool ok = true;
            for (uint32_t lv = 0; lv < dest.levels; lv++)
            {
                if (!NativeTexture::DecodeLevelRgba8(dest.mip[lv], src + off, dest.mipW[lv],
                                                     dest.mipH[lv], fmt, pal, tlutFmt))
                {
                    ok = false;
                    break;
                }
                batch.tex[m].mipRgba[lv] = dest.mip[lv];
                batch.tex[m].mipW[lv] = dest.mipW[lv];
                batch.tex[m].mipH[lv] = dest.mipH[lv];
                off += GXTex_Size(fmt, dest.mipW[lv], dest.mipH[lv]);
            }
            if (!ok)
            {
                NativeRender_AbandonTexDecode(key, contentHash);
                batch.tex[m].rgba = nullptr;
                batch.tex[m].use = false;
                texDecodeNs += nsSince(tDec);
                continue;
            }
            NativeTexture::Upload sealed{};
            if (!NativeRender_FinishTexDecode(key, contentHash, sealed))
            {
                NativeRender_AbandonTexDecode(key, contentHash);
                batch.tex[m].rgba = nullptr;
                batch.tex[m].use = false;
                texDecodeNs += nsSince(tDec);
                continue;
            }
            batch.tex[m].rgba = dest.mip[0];
            // Upload pointer retargeted at Seal (stable HostTexPixels::upload).
            batch.tex[m].nativeUpload = nullptr;
            texDecodeMaps++;
        }
        texDecodeNs += nsSince(tDec);
    }

        // A140/A160: seal Flush prep sticky for the next non-empty Flush (TEV-only BP flushes hit).
        if (GfxNative_NestedCpuOptEnabled())
        {
            s_a140FlushSticky.valid = true;
            s_a140FlushSticky.matGen = NativeBP::MaterialGeneration();
            s_a140FlushSticky.pipeGen = NativeBP::PipelineGeneration();
            s_a140FlushSticky.texGen = s_a140TexGen;
            s_a140FlushSticky.xfGen = s_xfGeneration;
            s_a140FlushSticky.xfRegGen = liveXfRegGen;
            s_a140FlushSticky.bp20 = tl;
            s_a140FlushSticky.bp21 = br;
            s_a140FlushSticky.bp59 = so;
            s_a140FlushSticky.components = s_batchComponents;
            s_a140FlushSticky.cullKey = cullKey;
            s_a140FlushSticky.usedMaps = usedMaps;
            s_a140FlushSticky.viewport = batch.viewport;
            s_a140FlushSticky.scissor = batch.scissor;
            s_a140FlushSticky.vs = batch.vs;
            s_a140FlushSticky.flipX = flipX;
            s_a140FlushSticky.flipY = flipY;
            s_a140FlushSticky.materialSnap = batch.materialSnap;
            s_a140FlushSticky.pipelineSnap = batch.pipelineSnap;
            s_a140FlushSticky.hasShaderKeys = batch.hasShaderKeys;
            s_a140FlushSticky.vsKey = batch.vsKey;
            s_a140FlushSticky.psKey = batch.psKey;
            std::memcpy(s_a140FlushSticky.tex, batch.tex, sizeof(s_a140FlushSticky.tex));
            std::memcpy(s_a140FlushSticky.texW, texW, sizeof(texW));
            std::memcpy(s_a140FlushSticky.texH, texH, sizeof(texH));
        }
    } // !a140PrepHit

    // A160: full sticky hit kept live viewport; refill VS (proj/materials) from current XF.
    // A165: when XF mem generation is unchanged since the last FillVS, reuse prior vs/flip
    // (paramGeneration stays stable → more A128 desc stickyFull). A166 may still skip FillPS.
    if (a140PrepHit && a160Flush)
    {
        static uint64_t s_a165LastVsXfGen = 0;
        static VSConstants s_a165LastVs{};
        static float s_a165FlipX = 1.0f, s_a165FlipY = 1.0f;
        static bool s_a165VsValid = false;
        if (GfxNative_StickyVsSkipEnabled() && s_a165VsValid && s_a165LastVsXfGen == s_xfGeneration)
        {
            batch.vs = s_a165LastVs;
            flipX = s_a165FlipX;
            flipY = s_a165FlipY;
            GfxNative_NoteA165StickyVsSkip();
        }
        else
        {
            FillVSConstants(batch.vs, &flipX, &flipY);
            s_a165LastVs = batch.vs;
            s_a165FlipX = flipX;
            s_a165FlipY = flipY;
            s_a165LastVsXfGen = s_xfGeneration;
            s_a165VsValid = true;
            GfxNative_NoteA165StickyVsFill();
        }
    }

    s_xfDirty = false;
    s_xfDirtyBegin = 0;
    s_xfDirtyEnd = 0;

    const uint64_t tPrepEnd = freq ? Platform_PerfCounter() : 0;
    // A166: TEV 0xE0–0xE7 / konst / alpha / ind can change without materialGeneration.
    // Fingerprint those BP words + tex dims; skip FillPS when unchanged (raises desc stickyFull).
    {
        static uint64_t s_a166LastFp = 0;
        static PSConstants s_a166LastPs{};
        static bool s_a166Valid = false;
        auto mix = [](uint64_t& h, uint32_t v) {
            h ^= v;
            h *= 0x100000001b3ull;
        };
        uint64_t fp = 0xcbf29ce484222325ull;
        for (int i = 0; i < 8; i++)
            mix(fp, BP(0xE0 + i));
        mix(fp, BP(0xF3));
        mix(fp, BP(0x42));
        mix(fp, BP(0xF4));
        mix(fp, BP(0xF5));
        for (int i = 0; i < 2; i++)
            mix(fp, BP(0x25 + i));
        for (int i = 0; i < 9; i++)
            mix(fp, BP(0x06 + i));
        for (int i = 0; i < 6; i++)
            mix(fp, BP(0xEE + i));
        mix(fp, BP(0xE8));
        for (int i = 0; i < 5; i++)
            mix(fp, BP(0xE9 + i));
        for (int i = 0; i < 4; i++)
            for (int c = 0; c < 4; c++)
                mix(fp, (uint32_t)g_tevKonst[i][c]);
        for (int i = 0; i < 8; i++)
        {
            mix(fp, texW[i]);
            mix(fp, texH[i]);
        }
        mix(fp, (uint32_t)s_scale);
        // FillPS also samples XF viewport floats for fog/depth — invalidate with XF mem gen.
        mix(fp, (uint32_t)s_xfGeneration);
        mix(fp, (uint32_t)(s_xfGeneration >> 32));
        if (GfxNative_StickyPsSkipEnabled() && s_a166Valid && fp == s_a166LastFp)
        {
            batch.ps = s_a166LastPs;
            GfxNative_NoteA166StickyPsSkip();
        }
        else
        {
            FillPSConstants(batch.ps, texW, texH);
            s_a166LastPs = batch.ps;
            s_a166LastFp = fp;
            s_a166Valid = true;
            GfxNative_NoteA166StickyPsFill();
        }
    }

    // Preserve A3x topology invalidation principle on the Vulkan path too.
    s_boundTopo = Topo::Invalid;

    // A190: DX11 A4A only — live batch → GxImmediateDraw → VkGx_DrawIndexedA4A.
    // No NativeRender_SubmitDraw / Seal/Assemble/retain on the production draw path.
    batch.thinFlushCandidate = !a160TexPartial;
    batch.thinMatGen = NativeBP::MaterialGeneration();
    batch.thinPipeGen = NativeBP::PipelineGeneration();
    batch.thinTexGen = s_a140TexGen;
    GfxNative_NoteA190A4ADraw();

    std::string err;
    const uint64_t tSubmit0 = freq ? Platform_PerfCounter() : 0;
    GxImmediateDraw imm{};
    imm.topo = batch.topo;
    imm.viewport = batch.viewport;
    imm.scissor = batch.scissor;
    imm.verts = batch.verts;
    imm.vertCount = batch.vertCount;
    imm.vertStride = batch.vertStride;
    imm.indices = batch.indices;
    imm.indexCount = batch.indexCount;
    imm.layout = batch.nativeVertexLayout;
    imm.xfmem = batch.xfmem;
    imm.xfFloatCount = batch.xfFloatCount;
    imm.xfDirty = batch.xfDirty;
    imm.xfDirtyBegin = batch.xfDirtyBegin;
    imm.xfDirtyEnd = batch.xfDirtyEnd;
    imm.xfGeneration = batch.xfGeneration;
    imm.vs = batch.vs;
    imm.ps = batch.ps;
    imm.materialSnap = batch.materialSnap;
    imm.vsKey = batch.vsKey;
    imm.psKey = batch.psKey;
    imm.hasShaderKeys = batch.hasShaderKeys;
    std::memcpy(imm.tex, batch.tex, sizeof(imm.tex));
    imm.usedMaps = batch.usedMaps;
    imm.pipelineSnap = batch.pipelineSnap;
    const bool drewOk = VkGx_DrawIndexedA4A(imm, err);
    if (!drewOk)
    {
        // A4d: device-lost latches; avoid flooding the log every draw.
        static bool s_loggedVkDrawFail = false;
        if (!s_loggedVkDrawFail || err.find("previously lost") == std::string::npos)
        {
            LOG_ERROR("vulkan gx draw failed: {}", err);
            if (err.find("previously lost") != std::string::npos) s_loggedVkDrawFail = true;
        }
    }
    else
    {
        A80_OnDraw();
        // A4i: log candidate sky/background draws (fog, no Z write, or large tex).
        static int s_bgLog = -1;
        static uint32_t s_bgLogLeft = 0;
        if (s_bgLog < 0)
        {
            const char* e = std::getenv("SCR_A4I_DRAW_LOG");
            s_bgLog = (e && e[0] && e[0] != '0') ? 1 : 0;
            s_bgLogLeft = 120;
        }
        if (s_bgLog && s_bgLogLeft && g_framesPresented >= 1800)
        {
            const bool interesting = batch.psKey.fogType != 0 || !batch.depthWrite ||
                                     (batch.tex[0].use && batch.tex[0].w >= 128) ||
                                     batch.cull == GfxCull::None;
            if (interesting)
            {
                float v0[3] = {};
                uint32_t pmtx = 0;
                if (batch.vertCount && batch.verts && batch.nativeVertexLayout)
                {
                    for (uint32_t ai = 0; ai < batch.nativeVertexLayout->attrCount; ai++)
                    {
                        const auto& a = batch.nativeVertexLayout->attrs[ai];
                        const uint8_t* base = (const uint8_t*)batch.verts + a.offset;
                        if (a.semantic == NativeVertex::Semantic::Position)
                            std::memcpy(v0, base, sizeof(v0));
                        if (a.semantic == NativeVertex::Semantic::MatrixIndices)
                            pmtx = (*(const uint32_t*)base) & 0xFF;
                    }
                }
                LOG_INFO("A4j-draw f={} idx={} z={}/{} cmp={} cull={} fog={:x} bm={:04x} cwm={:x} tex0={}x{} efb={:08x} "
                         "v0=({:.1f},{:.1f},{:.1f}) pmtx={} projType={} flipY={:.0f} vp=({:.0f},{:.0f},{:.0f},{:.0f}) sc=({},{},{},{})",
                         g_framesPresented, batch.indexCount, (int)batch.depthTest, (int)batch.depthWrite,
                         (int)batch.depthCompare, (int)batch.cull, batch.psKey.fogType, (unsigned)batch.blendMode,
                         (unsigned)batch.colorWriteMask,
                         batch.tex[0].use ? batch.tex[0].w : 0, batch.tex[0].use ? batch.tex[0].h : 0,
                         batch.tex[0].efbCopyAddr,
                         v0[0], v0[1], v0[2], pmtx,
                         NativeTransform::Reg(XF_PROJECTION + 6), batch.vs.depth[3],
                         batch.viewport.x, batch.viewport.y, batch.viewport.w, batch.viewport.h,
                         batch.scissor.x, batch.scissor.y, batch.scissor.w, batch.scissor.h);
                s_bgLogLeft--;
            }
        }
        // A5q: outdoor character/HUD RCA dump (SCR_A5Q_DRAW_DUMP=1). Bounded; no gameplay change.
        // Sample across XFBs (not first-N in one frame) so char+HUD span the outdoor window.
        static int s_a5qDump = -1;
        static uint32_t s_a5qDumpLeft = 0;
        static uint32_t s_a5qDumpBudget = 512;
        static uint32_t s_a5qDumpCharLeft = 0;
        static uint32_t s_a5qDumpHudLeft = 0;
        static uint32_t s_a5qDumpEvery = 30; // XFB stride between sample windows
        static uint32_t s_a5qDumpLastWin = ~0u;
        static uint32_t s_a5qDumpWinChar = 0;
        static uint32_t s_a5qDumpWinHud = 0;
        if (s_a5qDump < 0)
        {
            const char* e = std::getenv("SCR_A5Q_DRAW_DUMP");
            s_a5qDump = (e && e[0] && e[0] != '0') ? 1 : 0;
            if (const char* b = std::getenv("SCR_A5Q_DRAW_DUMP_N"))
            {
                const unsigned long n = std::strtoul(b, nullptr, 10);
                if (n > 0 && n < 100000) s_a5qDumpBudget = (uint32_t)n;
            }
            if (const char* b = std::getenv("SCR_A5Q_DRAW_DUMP_EVERY"))
            {
                const unsigned long n = std::strtoul(b, nullptr, 10);
                if (n > 0 && n < 100000) s_a5qDumpEvery = (uint32_t)n;
            }
            s_a5qDumpLeft = s_a5qDumpBudget;
            s_a5qDumpCharLeft = s_a5qDumpBudget / 2;
            s_a5qDumpHudLeft = s_a5qDumpBudget - s_a5qDumpCharLeft;
            if (s_a5qDump)
                LOG_INFO("A5q: DRAW_DUMP enabled (budget={} every={}xfb char/hud → out/a5q_draw_dump.jsonl)",
                         s_a5qDumpBudget, s_a5qDumpEvery);
        }
        if (s_a5qDump && s_a5qDumpLeft)
        {
            const char* st = MusicMod_CurrentStage();
            const bool outdoor = st && st[0] && std::strncmp(st, "stg", 3) == 0;
            if (outdoor && g_framesPresented >= 1800)
            {
                const uint32_t win = g_framesPresented / s_a5qDumpEvery;
                if (win != s_a5qDumpLastWin)
                {
                    s_a5qDumpLastWin = win;
                    s_a5qDumpWinChar = 0;
                    s_a5qDumpWinHud = 0;
                }
                const bool lit = (batch.vsKey.chan[0] & 2) != 0;
                const bool hudish = !batch.depthWrite && batch.psKey.numTevStages <= 4;
                const bool charish = lit && (batch.vsKey.components & VC_NRM) && batch.indexCount >= 64;
                // Prefer char (max 2/window); HUD (max 4/window) so one frame cannot exhaust budget.
                const bool takeChar = charish && s_a5qDumpCharLeft && s_a5qDumpWinChar < 2;
                const bool takeHud = !takeChar && hudish && s_a5qDumpHudLeft && s_a5qDumpWinHud < 4;
                if (takeChar || takeHud)
                {
                    auto u2f = [](uint32_t u) {
                        float f;
                        std::memcpy(&f, &u, sizeof(f));
                        return f;
                    };
                    const VkGxLastDrawInfo di = VkGx_LastDrawInfo();
                    const uint64_t vsKh = Hash64(&batch.vsKey, sizeof(batch.vsKey));
                    const uint64_t psKh = Hash64(&batch.psKey, sizeof(batch.psKey));
                    // Sample pos-matrix 0 (rows as GX stores) + first vertex mtx index if present.
                    const float m0[12] = {
                        u2f(g_gx.xfmem[0]),  u2f(g_gx.xfmem[1]),  u2f(g_gx.xfmem[2]),  u2f(g_gx.xfmem[3]),
                        u2f(g_gx.xfmem[4]),  u2f(g_gx.xfmem[5]),  u2f(g_gx.xfmem[6]),  u2f(g_gx.xfmem[7]),
                        u2f(g_gx.xfmem[8]),  u2f(g_gx.xfmem[9]),  u2f(g_gx.xfmem[10]), u2f(g_gx.xfmem[11]),
                    };
                    uint32_t pmtx = 0, nmtx = 0;
                    if (batch.vertCount && batch.verts && batch.nativeVertexLayout)
                    {
                        for (uint32_t ai = 0; ai < batch.nativeVertexLayout->attrCount; ai++)
                        {
                            const auto& a = batch.nativeVertexLayout->attrs[ai];
                            if (a.semantic != NativeVertex::Semantic::MatrixIndices) continue;
                            const uint32_t* m = (const uint32_t*)((const uint8_t*)batch.verts + a.offset);
                            pmtx = m[0] & 0xFF;
                            nmtx = m[1] & 0xFF;
                        }
                    }
                    LOG_INFO("A5q-draw f={} stage={} kind={} idx={} verts={} tev={} chans={:x}/{:x} fog={:x} "
                             "bm={:04x} depth={}/{} tex0 use={} {}x{} hash={:016x} efb={:08x} "
                             "xfGen={} maps={:02x} pmtx={} nmtx={} xfOff={:#x} frameSlot={} desc={:#x} "
                             "pipe={:#x} vsKey={:016x} psKey={:016x}",
                             g_framesPresented, st, charish ? "char" : "hud", batch.indexCount, batch.vertCount,
                             batch.psKey.numTevStages, batch.vsKey.chan[0], batch.vsKey.chan[2],
                             batch.psKey.fogType, (unsigned)batch.blendMode, (int)batch.depthTest,
                             (int)batch.depthWrite, (int)batch.tex[0].use, batch.tex[0].w, batch.tex[0].h,
                             (unsigned long long)batch.tex[0].contentHash, batch.tex[0].efbCopyAddr,
                             batch.xfGeneration, batch.usedMaps, pmtx, nmtx,
                             (unsigned long long)di.xfBindOffset, di.frameSlot,
                             (unsigned long long)di.descSetHandle, (unsigned long long)di.pipelineHandle,
                             (unsigned long long)vsKh, (unsigned long long)psKh);
                    {
                        std::ofstream jl("out/a5q_draw_dump.jsonl", std::ios::app);
                        if (jl)
                        {
                            jl << "{\"xfb\":" << g_framesPresented << ",\"stage\":\"" << st
                               << "\",\"kind\":\"" << (charish ? "char" : "hud")
                               << "\",\"drawId\":" << di.drawId << ",\"indexCount\":" << batch.indexCount
                               << ",\"vertCount\":" << batch.vertCount
                               << ",\"tev\":" << (int)batch.psKey.numTevStages
                               << ",\"chan0\":" << batch.vsKey.chan[0] << ",\"chan2\":" << batch.vsKey.chan[2]
                               << ",\"fog\":" << (int)batch.psKey.fogType
                               << ",\"blendMode\":" << batch.blendMode
                               << ",\"depthTest\":" << (batch.depthTest ? 1 : 0)
                               << ",\"depthWrite\":" << (batch.depthWrite ? 1 : 0)
                               << ",\"depthCompare\":" << (int)batch.depthCompare
                               << ",\"colorWriteMask\":" << (int)batch.colorWriteMask
                               << ",\"viewport\":[" << batch.viewport.x << "," << batch.viewport.y << ","
                               << batch.viewport.w << "," << batch.viewport.h << "]"
                               << ",\"scissor\":[" << batch.scissor.x << "," << batch.scissor.y << ","
                               << batch.scissor.w << "," << batch.scissor.h << "]"
                               << ",\"tex0\":{\"use\":" << (batch.tex[0].use ? 1 : 0)
                               << ",\"w\":" << batch.tex[0].w << ",\"h\":" << batch.tex[0].h
                               << ",\"key\":" << batch.tex[0].key
                               << ",\"contentHash\":" << batch.tex[0].contentHash
                               << ",\"efb\":" << batch.tex[0].efbCopyAddr
                               << ",\"wrapU\":" << (int)batch.tex[0].wrapU
                               << ",\"wrapV\":" << (int)batch.tex[0].wrapV << "}"
                               << ",\"xfGen\":" << batch.xfGeneration
                               << ",\"usedMaps\":" << batch.usedMaps
                               << ",\"posMtxIdx\":" << pmtx << ",\"nrmMtxIdx\":" << nmtx
                               << ",\"xfPos0\":[" << m0[0] << "," << m0[1] << "," << m0[2] << "," << m0[3]
                               << "," << m0[4] << "," << m0[5] << "," << m0[6] << "," << m0[7] << ","
                               << m0[8] << "," << m0[9] << "," << m0[10] << "," << m0[11] << "]"
                               << ",\"frameSlot\":" << di.frameSlot
                               << ",\"xfBindOffset\":" << di.xfBindOffset
                               << ",\"xfSlotBytes\":" << di.xfSlotBytes
                               << ",\"xfBuf\":" << di.xfBufHandle << ",\"descSet\":" << di.descSetHandle
                               << ",\"pipeline\":" << di.pipelineHandle << ",\"fence\":" << di.fenceHandle
                               << ",\"fenceSubmitted\":" << (di.fenceSubmitted ? 1 : 0)
                               << ",\"vsKeyHash\":" << vsKh << ",\"psKeyHash\":" << psKh
                               << ",\"vkVsKeyHash\":" << di.vsKeyHash << ",\"vkPsKeyHash\":" << di.psKeyHash
                               << "}\n";
                        }
                    }
                    s_a5qDumpLeft--;
                    if (takeChar)
                    {
                        s_a5qDumpCharLeft--;
                        s_a5qDumpWinChar++;
                    }
                    else
                    {
                        s_a5qDumpHudLeft--;
                        s_a5qDumpWinHud++;
                    }
                }
            }
        }
    }
    s_drawCalls++;
    s_midDrawIndexed++;
    if (FrameProfOn()) s_frameDrawIndexed++;
    const uint64_t submitNs = nsSince(tSubmit0);
    // prep ≈ body−decode−submit (batch construction + FillPS); clamp underflow.
    const uint64_t bodyNs = nsSince(tBody0);
    uint64_t prepNs = 0;
    if (bodyNs > texDecodeNs + submitNs) prepNs = bodyNs - texDecodeNs - submitNs;
    (void)tPrepEnd;
    GfxNative_NoteFlushDetail(bodyNs, texDecodeNs, prepNs, submitNs, texDecodeSkip, texDecodeMaps, true);
    // SealGeom committed the pending slot; do not Abandon — just reset accum flags.
    s_verts.clear();
    s_indices.clear();
    s_vkPackedAccum = false;
    return true;
}

static void Flush()
{
    if (s_indices.empty() || !s_ready)
    {
        const uint32_t vc = s_vkPackedAccum ? NativeRender_GeomPendingVertCount() : (uint32_t)s_verts.size();
        GfxNative_NoteFlushBegin(s_flushFromIndexedXf, true, vc, (uint32_t)s_indices.size());
        ClearVertexAccum();
        return;
    }
    const uint32_t vcBegin =
        s_vkPackedAccum ? NativeRender_GeomPendingVertCount() : (uint32_t)s_verts.size();
    GfxNative_NoteFlushBegin(s_flushFromIndexedXf, false, vcBegin, (uint32_t)s_indices.size());
    if (!FlushVulkan())
        LOG_ERROR("vulkan: FlushVulkan failed with pending geometry");
}

void Render_Draw(int prim, int vat, uint32_t count, const uint8_t* data, const VertexLayout& layout)
{
    if (!s_ready) return;

    // A92: seal CP/VAT/array/default-mtx for this draw before decode. Later g_gx
    // CP/XF writes must not alter fetch for vertices already being decoded.
    // A140: sticky-reuse when VAT/layout/CP arrays/XF mat indices are unchanged.
    NativeVertex::InputSnapshot inputSnap{};
    const uint32_t matA = NativeTransform::Reg(XF_MATINDEX_A);
    const uint32_t matB = NativeTransform::Reg(XF_MATINDEX_B);
    bool a140SnapHit = false;
    // A184: during DL IR replay, vatCache layout addresses are stable for the Replay()
    // stack frame — pointer match skips VertexLayout memcmp. Never stash &layout from FIFO
    // (parameter dies on return); ptr cleared when replay ends.
    const uint32_t dlReplayAddr = GxDl_ReplayActiveAddr();
    const bool layoutSame =
        s_a140InputValid &&
        ((dlReplayAddr && s_a140InputLayoutPtr == &layout) ||
         (std::memcmp(&layout, &s_a140InputLayout, sizeof(layout)) == 0));
    if (GfxNative_NestedCpuOptEnabled() && s_a140InputValid && vat == s_a140InputVat && matA == s_a140InputMatA &&
        matB == s_a140InputMatB && layoutSame)
    {
        a140SnapHit = true;
        for (int i = 0; i < 12; i++)
        {
            if (g_gx.cp[CP_ARRAY_BASE + i] != s_a140InputBases[i] ||
                g_gx.cp[CP_ARRAY_STRIDE + i] != s_a140InputStrides[i])
            {
                a140SnapHit = false;
                break;
            }
        }
    }
    if (a140SnapHit)
    {
        inputSnap = s_a140InputSnap;
        GfxNative_NoteA140InputSnapHit();
    }
    else
    {
        VertexLoader_CaptureInputSnapshot(vat, layout, inputSnap);
        if (GfxNative_NestedCpuOptEnabled())
        {
            s_a140InputSnap = inputSnap;
            s_a140InputVat = vat;
            s_a140InputLayout = layout;
            s_a140InputLayoutPtr = dlReplayAddr ? &layout : nullptr;
            s_a140InputMatA = matA;
            s_a140InputMatB = matB;
            for (int i = 0; i < 12; i++)
            {
                s_a140InputBases[i] = g_gx.cp[CP_ARRAY_BASE + i];
                s_a140InputStrides[i] = g_gx.cp[CP_ARRAY_STRIDE + i];
            }
            s_a140InputValid = true;
            GfxNative_NoteA140InputSnapMiss();
        }
    }

    uint32_t comps = VertexLoader_Components(inputSnap.layout);
    Topo topo = prim == 5 || prim == 6 ? Topo::Line : prim == 7 ? Topo::Point : Topo::Tri;
    const bool vkPacked = VkGx_IsActive();
    if (!s_indices.empty() && (topo != s_topo || comps != s_batchComponents))
        Flush();
    s_topo = topo;
    s_batchComponents = comps;
    s_batchLayout = inputSnap.layout; // retained for diagnostics; host layout uses components

    // A3v: skip non-player draws BEFORE vertex decode during player-only mid.
    // Interleaved env draws (~23k) were dominating mid CPU via Decode.
    const uint8_t defRow = inputSnap.defaultMtx[0];
    const bool direct = inputSnap.layout.posMtxIdx != 0;
    if (A3u_PlayerOnlyMidActive())
    {
        const uint8_t* rawMtx = (direct && count && inputSnap.layout.size) ? data : nullptr;
        const uint32_t rawStride = direct ? inputSnap.layout.size : 0;
        if (A3u_ShouldSkipDraw(direct, defRow, rawMtx, count, rawStride))
            return;
    }

    uint32_t base = 0;
    const uint8_t* decodedVerts = nullptr;
    uint32_t decodedStride = 0;
    const NativeVertex::Layout* packedLayout = nullptr;

    const uint64_t tDec0 = MidProfOn() ? Platform_PerfCounter() : 0;
    if (vkPacked)
    {
        NativeVertex::Layout lay{};
        if (!NativeVertex::FromHostComponents(comps, lay))
            return;
        packedLayout = NativeVertex::Intern(lay);
        if (s_vkPackedAccum && NativeRender_GeomPendingActive() &&
            NativeRender_GeomPendingLayout() != packedLayout)
            Flush();

        base = NativeRender_GeomPendingVertCount();
        uint8_t* dst = NativeRender_GeomAppendPacked(count, packedLayout->stride, packedLayout);
        if (!dst)
        {
            NativeRender_GeomAbandonPending();
            s_vkPackedAccum = false;
            s_verts.clear();
            s_indices.clear();
            return;
        }
        s_vkPackedAccum = true;
        // A178: only during A177 IR replay (stable DL hash) — key by dlAddr+off+count,
        // no per-draw stream hash (content covered by DL hash).
        bool decoded = false;
        const uint32_t dlAddr = GxDl_ReplayActiveAddr();
        if (dlAddr && GfxNative_DlVtxCacheEnabled() && count && data && packedLayout->stride &&
            count < 65536u)
        {
            const size_t packedBytes = (size_t)count * (size_t)packedLayout->stride;
            if (packedBytes && packedBytes <= (256u * 1024u))
            {
                auto mix = [](uint64_t h, uint64_t v) {
                    h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
                    return h;
                };
                const uint32_t off = (uint32_t)(uintptr_t)(data - PhysPtr(dlAddr));
                uint64_t key = mix(mix(mix(dlAddr, off), count), packedLayout->stride);
                key = mix(key, NativeTransform::Reg(XF_MATINDEX_A));
                key = mix(key, NativeTransform::Reg(XF_MATINDEX_B));
                for (int i = 0; i < 12; i++)
                {
                    key = mix(key, inputSnap.arrayBaseEa[i]);
                    key = mix(key, inputSnap.arrayStride[i]);
                }
                struct Slot
                {
                    uint64_t key = 0;
                    uint32_t count = 0;
                    uint32_t stride = 0;
                    uint64_t lastUse = 0;
                    std::vector<uint8_t> packed;
                    std::vector<uint8_t> skip;
                    bool valid = false;
                };
                static Slot slots[512];
                static uint64_t useGen = 1;
                Slot* hit = nullptr;
                Slot* victim = &slots[0];
                for (Slot& s : slots)
                {
                    if (s.valid && s.key == key && s.count == count && s.stride == packedLayout->stride &&
                        s.packed.size() == packedBytes)
                    {
                        hit = &s;
                        break;
                    }
                    if (!s.valid)
                    {
                        victim = &s;
                        break;
                    }
                    if (s.lastUse < victim->lastUse) victim = &s;
                }
                if (hit)
                {
                    std::memcpy(dst, hit->packed.data(), packedBytes);
                    s_skip = hit->skip;
                    hit->lastUse = ++useGen;
                    GfxNative_NoteA178DlVtxHit();
                    decoded = true;
                }
                else
                {
                    GfxNative_NoteA178DlVtxMiss();
                    if (!VertexLoader_DecodePacked(inputSnap, data, count, *packedLayout, dst, s_skip))
                    {
                        NativeRender_GeomAbandonPending();
                        s_vkPackedAccum = false;
                        s_verts.clear();
                        s_indices.clear();
                        return;
                    }
                    victim->key = key;
                    victim->count = count;
                    victim->stride = packedLayout->stride;
                    victim->lastUse = ++useGen;
                    victim->packed.assign(dst, dst + packedBytes);
                    victim->skip = s_skip;
                    victim->valid = true;
                    decoded = true;
                }
            }
        }
        if (!decoded)
        {
            if (!VertexLoader_DecodePacked(inputSnap, data, count, *packedLayout, dst, s_skip))
            {
                NativeRender_GeomAbandonPending();
                s_vkPackedAccum = false;
                s_verts.clear();
                s_indices.clear();
                return;
            }
        }
        decodedVerts = dst;
        decodedStride = packedLayout->stride;
    }
    else
    {
        if (s_vkPackedAccum)
        {
            NativeRender_GeomAbandonPending();
            s_vkPackedAccum = false;
        }
        base = (uint32_t)s_verts.size();
        s_verts.resize(base + count);
        VertexLoader_Decode(inputSnap, data, count, s_verts.data() + base, s_skip);
        decodedVerts = reinterpret_cast<const uint8_t*>(s_verts.data() + base);
        decodedStride = (uint32_t)sizeof(HostVertex);
    }
    if (MidProfOn() && tDec0)
    {
        const uint64_t freq = Platform_PerfFrequency();
        if (freq)
            s_midDrawDecodeNs += (Platform_PerfCounter() - tDec0) * 1000000000ull / freq;
        s_midDrawCount++;
    }

    const uint8_t* mtxBase = nullptr;
    if (count && decodedVerts)
    {
        if (vkPacked && packedLayout)
        {
            for (uint32_t ai = 0; ai < packedLayout->attrCount; ai++)
            {
                if (packedLayout->attrs[ai].semantic == NativeVertex::Semantic::MatrixIndices)
                {
                    mtxBase = decodedVerts + packedLayout->attrs[ai].offset;
                    break;
                }
            }
        }
        else
            mtxBase = decodedVerts + offsetof(HostVertex, mtx);
    }
    if (!s_replayIsolation)
        A3u_OnDrawClassify(direct, defRow, mtxBase, count, decodedStride);
    // A7j: GX prim → host list topology + U32 indices (shared with NativeDraw tests).
    NativeDraw::Topology expandedTopo = NativeDraw::Topology::TriangleList;
    const uint8_t* skipPtr = s_skip.empty() ? nullptr : s_skip.data();
    if (!NativeDraw::ExpandGxPrimitive(prim, base, count, skipPtr, s_indices, expandedTopo))
    {
        // Unsupported / failed expansion — drop this prim's verts from the batch.
        if (vkPacked)
        {
            // Pending slot already grew; abandon whole pending batch.
            NativeRender_GeomAbandonPending();
            s_vkPackedAccum = false;
            s_indices.clear();
        }
        else
            s_verts.resize(base);
        return;
    }
    (void)expandedTopo; // batch topo comes from prim class (Tri/Line/Point) above
    // A3a: attribute after decode so PNMTXIDX reflects actual vertex selection.
    if (A3a_DrawAttrEnabled() && count && decodedVerts)
        A3a_OnDraw(prim, vat, count, decodedVerts, decodedStride, layout);
    const uint32_t accumVerts =
        vkPacked ? NativeRender_GeomPendingVertCount() : (uint32_t)s_verts.size();
    if (accumVerts > 60000)
        Flush();
}

void Render_Flush() { Flush(); }

void Render_SetFlushOriginIndexedXf(bool fromIndexedXf) { s_flushFromIndexedXf = fromIndexedXf; }

bool Render_HasPendingDraw() { return !s_indices.empty(); }

void Render_OnXF(uint32_t addr, uint32_t count, bool indexed)
{
    if (addr < 0x1000) MarkXfDirtyRange(addr, count);
    // Channel / dual-tex / texmtx XF regs feed VSKey — invalidate when deferred.
    if (GxDefer_Enabled() && addr >= XF_NUMCOLORS && addr < XF_POSTMTXINFO + 8)
        GxDefer_Mark(GxDeferFamily::Light | GxDeferFamily::GenMode);
    // A1b: first full pos-matrix-0 upload of the XFB frame ≈ guest view/modelview seed.
    if (A1b_PoseCaptureEnabled() && addr == 0 && count >= 12)
    {
        float m[12];
        for (int i = 0; i < 12; i++)
        {
            union { uint32_t u; float f; } c;
            c.u = g_gx.xfmem[i];
            m[i] = c.f;
        }
        A1b_OnXfPosMtx0(m);
    }
    if (A1c_GxCaptureEnabled())
        A1c_OnXfLoad(addr, count, indexed);
    // A3a: re-apply scratch override after FIFO LoadXF during isolation only.
    if (A3a_MatrixOverrideEnabled() && s_replayIsolation)
        A3a_OnXfLoadIsolation(addr, count);
    if (A3b_CameraInterpEnabled() && s_replayIsolation)
        A3b_OnXfLoadIsolation(addr, count);
}

void Render_OnCP(uint32_t reg)
{
    // vertex format changes only affect future draws (layout is decoded per draw)
    if (reg >= 0x30 && reg < 0x50) Flush();
}

static void DoEFBCopy();
static void EFBPeek_FrameEnd() {}

void Render_OnBP(uint32_t reg, uint32_t oldValue, uint32_t newValue)
{
    if (reg == 0x52)
    {
        NativeBP::NoteSideEffect(reg);
        DoEFBCopy();
        return;
    }
    if (reg == 0x65)   // TLUT load
    {
        NativeBP::NoteSideEffect(reg);
        uint32_t ramAddr = (NativeBP::Reg(0x64) & 0xFFFFFF) << 5;
        uint32_t tmemAddr = (newValue & 0x3FF) << 9;
        uint32_t count = ((newValue >> 10) & 0x7FF) * 32;
        if (tmemAddr + count <= sizeof(s_tmem))
            memcpy(s_tmem + tmemAddr, PhysPtr(ramAddr), count);
        Render_A140NoteTexStateChange();
        return;
    }
    if (reg >= 0xE0 && reg <= 0xE7)
    {
        NativeBP::NoteSideEffect(reg);
        // TEV color/konst registers: type bit 23 selects konst
        uint32_t idx = (reg - 0xE0) >> 1;
        bool isKonst = (newValue >> 23) & 1;
        if (isKonst)
        {
            if ((reg & 1) == 0)
            {
                g_tevKonst[idx][0] = newValue & 0xFF;
                g_tevKonst[idx][3] = (newValue >> 12) & 0xFF;
            }
            else
            {
                g_tevKonst[idx][2] = newValue & 0xFF;
                g_tevKonst[idx][1] = (newValue >> 12) & 0xFF;
            }
            // konst writes do not change the color register itself
            NativeBP::ForceReg(reg, oldValue);
        }
        return;
    }
}

// ------------------------------------------------------------------ EFB copy / clear / present
struct UtilCB { float rect[4]; float uv[4]; float color[4]; float params[4]; int32_t iparams[4]; };

static void ClearEFB(int x0, int y0, int x1, int y1)
{
    // A3u player-only mid: scratch already holds retained pre-player colour+depth.
    // Do not wipe that background with archived clear ops in the player segment.
    if (A3u_PlayerOnlyMidActive()) return;
    if (VkGx_IsActive())
    {
        // A7e: capture mutable BP clear state once at the GX boundary into a host request.
        bool colorUpd = (BP(0x41) >> 3) & 1;
        bool alphaUpd = ((BP(0x41) >> 4) & 1) && PixelFormat() == 1;
        bool zUpd = (BP(0x40) >> 4) & 1;
        uint32_t ar = BP(0x4F), gb = BP(0x50);
        NativeClearRequest clear{};
        clear.x0 = x0;
        clear.y0 = y0;
        clear.x1 = x1;
        clear.y1 = y1;
        clear.color[0] = (ar & 0xFF) / 255.0f;
        clear.color[3] = ((ar >> 8) & 0xFF) / 255.0f;
        clear.color[1] = ((gb >> 8) & 0xFF) / 255.0f;
        clear.color[2] = (gb & 0xFF) / 255.0f;
        if (PixelFormat() != 1) clear.color[3] = 1.0f;
        {
            static int s_mag = -1;
            if (s_mag < 0)
            {
                const char* e = std::getenv("SCR_A4I_MAGENTA_CLEAR");
                s_mag = (e && e[0] && e[0] != '0') ? 1 : 0;
            }
            if (s_mag)
            {
                clear.color[0] = 1.0f;
                clear.color[1] = 0.0f;
                clear.color[2] = 1.0f;
            }
        }
        clear.depth = (float)(BP(0x51) & 0xFFFFFF) / 16777216.0f;
        clear.clearColor = colorUpd || alphaUpd;
        clear.clearDepth = zUpd;
        // A197: DX11-shaped — live clear → VkGx_ClearEfb (no Seal/Record/FrameCommand).
        std::string err;
        if (!VkGx_ClearEfb(clear.x0, clear.y0, clear.x1, clear.y1, clear.color[0], clear.color[1],
                           clear.color[2], clear.color[3], clear.depth, clear.clearColor,
                           clear.clearDepth, err))
            LOG_ERROR("vulkan gx clear failed: {}", err);
        else
        {
            GfxNative_NoteA197DirectClear();
            A80_OnEfbClear(clear.clearColor);
        }
        s_boundTopo = Topo::Invalid;
        return;
    }
}

void Renderer_RepeatLastXfb()
{
    // A7v: D3D11 last-XFB repeat removed; Vulkan presents only on guest XFB copy.
}

int g_screenshotEvery = 0;   // frames between automatic screenshots (0 = off)
uint32_t g_screenshotStart = 0;

// A5q: scene-marker sidecar next to each --shots BMP (stage-aligned compare, not ordinal MAE).
static char s_shotStage[32]{};
static uint32_t s_shotStageEnterXfb = 0;
static void NoteStageForShots()
{
    const char* st = MusicMod_CurrentStage();
    if (!st || !st[0]) return;
    if (std::strncmp(s_shotStage, st, sizeof(s_shotStage)) == 0) return;
    std::snprintf(s_shotStage, sizeof(s_shotStage), "%s", st);
    s_shotStageEnterXfb = g_framesPresented;
}
static void WriteShotSidecar(const char* bmpPath, const char* renderer)
{
    if (!bmpPath || !bmpPath[0]) return;
    NoteStageForShots();
    std::string metaPath = std::string(bmpPath) + ".json";
    std::ofstream out(metaPath, std::ios::trunc);
    if (!out) return;
    uint64_t draws = 0, texUp = 0, hashMiss = 0, texHits = 0, efb = 0, xfUp = 0;
    uint64_t xfGen = 0;
    if (std::strcmp(renderer, "vulkan") == 0)
    {
        auto st = VkGx_Stats();
        draws = st.draws;
        texUp = st.texUploads;
        hashMiss = st.texCacheHashMiss;
        texHits = st.texCacheHits;
        efb = st.efbCopies;
        xfUp = st.xfUploads;
        xfGen = st.xfGenRecorded;
    }
    const char* stage = s_shotStage[0] ? s_shotStage : "";
    const uint32_t since = (s_shotStageEnterXfb && g_framesPresented >= s_shotStageEnterXfb)
                               ? (g_framesPresented - s_shotStageEnterXfb)
                               : 0u;
    // Optional A1b pose (SCR_A1B_POSE_CAPTURE=1) — player/camera for marker pairing.
    // Note: enabling A1b on Vulkan currently hangs the GX thread within ~10s; keep off for VK runs.
    float ppos[3] = {};
    float cpos[3] = {};
    float viewT[3] = {};
    int playerOk = 0, camOk = 0, viewOk = 0;
    uint64_t poseSeq = 0, poseSim = 0;
    if (A1b_PoseCaptureEnabled())
    {
        A1bPoseSnap snap{};
        if (A1b_GetCurrent(snap))
        {
            poseSeq = snap.seq;
            poseSim = snap.simFrameId;
            if (snap.playerValid)
            {
                playerOk = 1;
                ppos[0] = snap.playerPos[0];
                ppos[1] = snap.playerPos[1];
                ppos[2] = snap.playerPos[2];
            }
            if (snap.cameraNodeValid)
            {
                camOk = 1;
                cpos[0] = snap.cameraPos[0];
                cpos[1] = snap.cameraPos[1];
                cpos[2] = snap.cameraPos[2];
            }
            if (snap.viewMtxValid)
            {
                viewOk = 1;
                viewT[0] = snap.viewMtx.m[3];
                viewT[1] = snap.viewMtx.m[7];
                viewT[2] = snap.viewMtx.m[11];
            }
        }
    }
    // XF pos-matrix 0 translation + fingerprint over first 4 pos matrices (canonical g_gx.xfmem).
    float xfT[3] = {};
    uint64_t xfFp = 0;
    {
        auto u2f = [](uint32_t u) {
            float f;
            std::memcpy(&f, &u, sizeof(f));
            return f;
        };
        xfT[0] = u2f(g_gx.xfmem[3]);
        xfT[1] = u2f(g_gx.xfmem[7]);
        xfT[2] = u2f(g_gx.xfmem[11]);
        xfFp = Hash64(g_gx.xfmem, 48 * sizeof(uint32_t)); // matrices 0..3 (12 floats each)
    }
    const double scriptT = Gamepad_ScriptElapsedSec();
    const int scriptXfb = Gamepad_ScriptUsesXfbPace() ? 1 : 0;
    const double outdoorSec = (stage[0] && std::strncmp(stage, "stg", 3) == 0) ? (since / 60.0) : 0.0;
    out << "{\n"
        << "  \"path\": \"" << bmpPath << "\",\n"
        << "  \"renderer\": \"" << renderer << "\",\n"
        << "  \"stage\": \"" << stage << "\",\n"
        << "  \"xfb\": " << g_framesPresented << ",\n"
        << "  \"xfb_since_stage\": " << since << ",\n"
        << "  \"outdoor_xfb_sec\": " << outdoorSec << ",\n"
        << "  \"guest_vi\": " << Perf_GuestFrameIndex() << ",\n"
        << "  \"script_t\": " << scriptT << ",\n"
        << "  \"script_by_xfb\": " << scriptXfb << ",\n"
        << "  \"shot_ordinal\": "
        << (g_screenshotEvery > 0 ? (g_framesPresented / (uint32_t)g_screenshotEvery) : 0u) << ",\n"
        << "  \"draws\": " << draws << ",\n"
        << "  \"texUploads\": " << texUp << ",\n"
        << "  \"texCacheHits\": " << texHits << ",\n"
        << "  \"texCacheHashMiss\": " << hashMiss << ",\n"
        << "  \"efbCopies\": " << efb << ",\n"
        << "  \"xfUploads\": " << xfUp << ",\n"
        << "  \"xfGen\": " << xfGen << ",\n"
        << "  \"xfFp\": " << xfFp << ",\n"
        << "  \"xfPos0T\": [" << xfT[0] << ", " << xfT[1] << ", " << xfT[2] << "],\n"
        << "  \"poseSeq\": " << poseSeq << ",\n"
        << "  \"poseSim\": " << poseSim << ",\n"
        << "  \"playerOk\": " << playerOk << ",\n"
        << "  \"playerPos\": [" << ppos[0] << ", " << ppos[1] << ", " << ppos[2] << "],\n"
        << "  \"camOk\": " << camOk << ",\n"
        << "  \"camPos\": [" << cpos[0] << ", " << cpos[1] << ", " << cpos[2] << "],\n"
        << "  \"viewOk\": " << viewOk << ",\n"
        << "  \"viewT\": [" << viewT[0] << ", " << viewT[1] << ", " << viewT[2] << "]\n"
        << "}\n";
    LOG_INFO("A5q-shot-meta: renderer={} stage={} xfb={} since_stage={} outdoor_sec={:.1f} script_t={:.2f} "
             "xfFp={:016x} playerOk={} path={}",
             renderer, stage[0] ? stage : "-", g_framesPresented, since, outdoorSec, scriptT,
             (unsigned long long)xfFp, playerOk, metaPath);
}
static std::atomic<bool> s_userScreenshot{ false };

void Renderer_RequestScreenshot() { s_userScreenshot.store(true, std::memory_order_relaxed); }

static void DoEFBCopy()
{
    using clock = std::chrono::steady_clock;
    uint32_t ctl = BP(0x52);
    uint32_t src = BP(0x49), size = BP(0x4A);
    int sx = src & 0x3FF, sy = (src >> 10) & 0x3FF;
    int sw = (size & 0x3FF) + 1, sh = ((size >> 10) & 0x3FF) + 1;
    bool toXFB = (ctl >> 14) & 1;
    bool clear = (ctl >> 11) & 1;
    bool half = (ctl >> 9) & 1;
    uint32_t destAddr = (BP(0x4B) & 0xFFFFFF) << 5;

    if (VkGx_IsActive())
    {
        // A191: DX11-shaped — drain pending geom only; empty Flush is a no-op skip
        // (ApplyBp already flushed before OnBP for 0x52 in the common path).
        if (Render_HasPendingDraw())
            Flush();
        else if (GfxNative_A191Enabled())
            GfxNative_NoteA191EfbEmptyFlushSkip();
        s_boundTopo = Topo::Invalid;
        // A191: coalesce identical EFB→tex (non-XFB, no clear) within the same GX frame.
        if (GfxNative_A191Enabled() && !toXFB && !clear)
        {
            static uint32_t s_coalesceFrame = ~0u;
            static uint32_t s_coalesceCtl = 0, s_coalesceSrc = 0, s_coalesceSize = 0, s_coalesceDest = 0;
            if (s_coalesceFrame == s_frame && s_coalesceCtl == ctl && s_coalesceSrc == src &&
                s_coalesceSize == size && s_coalesceDest == destAddr)
            {
                GfxNative_NoteA191EfbEmptyFlushSkip();
                return;
            }
            s_coalesceFrame = s_frame;
            s_coalesceCtl = ctl;
            s_coalesceSrc = src;
            s_coalesceSize = size;
            s_coalesceDest = destAddr;
        }
        if (toXFB)
        {
            if (s_replayIsolation) return;
            // A197: DX11-shaped — live rect → VkGx_PresentXfb + EndFrame (no Seal/Record).
            std::string err;
            const auto txfb = clock::now();
            if (!VkGx_PresentXfb(sx, sy, sw, sh, err))
                LOG_ERROR("vulkan gx present xfb failed: {}", err);
            else
            {
                NativeRender::EndFrame(nullptr);
                GfxNative_NoteA197DirectXfb();
                s_a104CopyStats.xfbCalls++;
                s_a104CopyStats.xfbNs +=
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - txfb).count();
                g_framesPresented++;
                NoteStageForShots();
                extern void Perf_OnXfbCopy();
                Perf_OnXfbCopy();
                A100_OnToXfb(g_framesPresented, destAddr);
                A100_OnPresent(g_framesPresented);
                if (g_screenshotEvery && g_framesPresented >= g_screenshotStart &&
                    (g_framesPresented % (uint32_t)g_screenshotEvery) == 0)
                {
                    const char* shotPrefix = std::getenv("SCR_VK_SHOT_PREFIX");
                    if (!shotPrefix || !shotPrefix[0]) shotPrefix = "out/a4h_vk_shot";
                    char path[128];
                    snprintf(path, sizeof(path), "%s_%04u.bmp", shotPrefix,
                             g_framesPresented / (uint32_t)g_screenshotEvery);
                    std::string shotErr;
                    if (!VkGx_SaveEfbBmp(sx, sy, sw, sh, path, shotErr))
                        LOG_WARN("vulkan gx screenshot failed: {}", shotErr);
                    else
                    {
                        LOG_INFO("vulkan gx screenshot {}", path);
                        WriteShotSidecar(path, "vulkan");
                    }
                }
                static uint32_t s_vkLog = 0;
                if ((++s_vkLog % 300) == 1)
                {
                    auto st = VkGx_Stats();
                    const auto& nr = NativeRender_Stats();
                    LOG_INFO("vulkan gx: frames={} draws={} verts={} idx={} pipes hit/miss={}/{} "
                             "shader hit/miss={}/{} spv ok/fail={}/{} texUp={} texCacheHit/hashMiss={}/{} "
                             "mipUp={} efbCopy={} "
                             "(inline/sync={}/{} softFlush={} fenceWaitMs={:.1f}) xfUp={} xfDedup={} "
                             "xfBytes={} xfMemcpyMs={:.1f} descUp={} descHit/miss={}/{} "
                             "presentWaitMs={:.1f} drawFlushMs={:.1f} xfHW={} unsup={} "
                             "a7aSubmit={} a7aXfSeal={} a7aXfSealMiB={:.2f} a7aXfReuse={} a7aFail={} "
                             "a7bGeomSeal={} a7bVertMiB={:.2f} a7bIdxMiB={:.2f} a7bGeomReuse={} "
                             "a7bGeomFail={} a7bGeomEmpty={} "
                             "a7cTexMap={} a7cTexPix={} a7cTexShare={} a7cTexMiB={:.2f} "
                             "a7cTexIdOnly={} a7cTexEfb={} a7cSamp={} a7cTexFail={} a7cTexEnt={} "
                             "a7dMatSeal={} a7dMatShare={} a7dMatFail={} a7dShaderIds={} "
                             "a7eClear={}/{} a7eEfb={}/{} a7eXfb={}/{} a7eFail={}/{}/{} "
                             "a7fIr={} a7fHit/miss={}/{} a7fUnique={} a7fFail={} "
                             "a7gLay={} a7gHit/miss={}/{} a7gUnique={} a7gFail={} a7gMatchFail={} "
                             "a7hPack={} a7hInMiB={:.2f} a7hOutMiB={:.2f} a7hPackFail={} "
                             "a7iDirect={} a7iVerts={} a7iOutMiB={:.2f} a7iAvoidMiB={:.2f} "
                             "a7iSeal={} a7iFail={} a7iAbandon={} "
                             "a7jCmd={} a7jUnique={} a7jIdxMiB={:.2f} a7jIdxFail={} "
                             "a7jTopo={}/{}/{} "
                             "a7kPipe={} a7kUnique={} a7kHit/miss={}/{} "
                             "a7lPkt={} a7lFail={} a7lEmpty={} a7lSubmit={} a7lSealMs={:.1f} "
                             "a7mEfbLook={}/{}/{} a7mFresh=same{}/fp{}/mis{}/nofp{} "
                             "a7nDecPrep={} a7nDecHit/miss={}/{} a7nDecFin={} a7nDecFail={} "
                             "a7nUpNative={} a7nDirectMiB={:.2f} "
                             "a7oParamSeal={} a7oParamMiB={:.2f} "
                             "a7pResLay={} a7pResBind={} a7pResFail={} "
                             "a7qRetain={}/{} a7qTexRetireQ/D={}/{} a7qEfbRetireQ/D={}/{} "
                             "a7qTexGen={} a7qWaitAll={} a7qShutdownDrain={} "
                             "a7rFrmCmd={} a7rFrmEnd={} a7rFrmFail={}/{} "
                             "a7sRtSeal={} a7sPkt/Clr/Efb={}/{}/{} a7sRtFail={} "
                             "a7tAttPub={} a7tAttLook={}/{} a7tAttMiss={} "
                             "a7uInit={}/{} a7uGxCompat={} "
                             "a87Ir={} a87GxFb={} a87IrSkip={}",
                             g_framesPresented, st.draws, st.vertices, st.indices, st.pipelineHits,
                             st.pipelineMisses, st.shaderCacheHits, st.shaderCacheMisses, st.spvCompileOk,
                             st.spvCompileFail, st.texUploads, st.texCacheHits, st.texCacheHashMiss,
                             st.texMipUploads, st.efbCopies,
                             st.efbCopyInline, st.efbCopySynced, st.efbCopySoftFlushes,
                             st.efbCopyFenceWaitNs / 1e6, st.xfUploads, st.xfDedupHits, st.xfBytesUploaded,
                             st.xfMemcpyNs / 1e6, st.descUpdates, st.descCacheHits, st.descCacheMisses,
                             st.presentWaitNs / 1e6, st.presentDrawFlushNs / 1e6, st.xfRingHighWater,
                             st.unsupportedOps,                              nr.drawsSubmitted, nr.xfSeals,
                             nr.xfSealBytes / (1024.0 * 1024.0), nr.xfSealReuse, nr.drawFails,
                             nr.geomSeals, nr.vertSealBytes / (1024.0 * 1024.0),
                             nr.indexSealBytes / (1024.0 * 1024.0), nr.geomAlreadySealed,
                             nr.geomSealFails, nr.geomEmpty, nr.texMapsSealed, nr.texPixelSeals,
                             nr.texSealShared, nr.texSealBytes / (1024.0 * 1024.0), nr.texIdentityOnly,
                             nr.texEfbSealed, nr.sampSealed, nr.texSealFails, nr.texCacheEntries,
                             nr.matSeals, nr.matSealShared, nr.matSealFails, nr.shaderIdentities,
                             nr.clearSeals, nr.clearExecs, nr.efbSeals, nr.efbExecs, nr.xfbSeals,
                             nr.xfbExecs, nr.clearFails, nr.efbFails, nr.xfbFails,
                             nr.shaderIrTranslations, nr.shaderIrInternHits, nr.shaderIrInternMisses,
                             nr.shaderIrUnique, nr.shaderIrFails,
                             nr.vertLayoutTranslations, nr.vertLayoutInternHits,
                             nr.vertLayoutInternMisses, nr.vertLayoutUnique, nr.vertLayoutFails,
                             nr.vertLayoutMatchFails, nr.vertPacks,
                             nr.vertPackBytesIn / (1024.0 * 1024.0),
                             nr.vertPackBytesOut / (1024.0 * 1024.0), nr.vertPackFails,
                             nr.vertDirectAppends, nr.vertDirectVerts,
                             nr.vertDirectBytes / (1024.0 * 1024.0),
                             nr.vertHostVertexBytesAvoided / (1024.0 * 1024.0), nr.vertDirectSeals,
                             nr.vertDirectFails, nr.vertDirectAbandons, nr.drawCmdSeals,
                             nr.drawCmdUnique, nr.indexBytesSealed / (1024.0 * 1024.0),
                             nr.indexValidationFails, nr.topoTri, nr.topoLine, nr.topoPoint,
                             nr.pipeSeals, nr.pipeUnique, nr.pipeInternHits, nr.pipeInternMisses,
                             nr.packetSeals, nr.packetFails, nr.packetEmpty, nr.packetSubmits,
                             nr.packetSealNs / 1e6, st.efbLookupAttempts, st.efbLookupHits,
                             st.efbLookupMisses, st.efbFreshSameFrame, st.efbFreshFpMatch,
                             st.efbFreshFpMismatch, st.efbFreshNoFp, nr.texDecodePrepare,
                             nr.texDecodeHit, nr.texDecodeMiss, nr.texDecodeFinish,
                             nr.texDecodeFail, nr.texUploadNative,
                             nr.texDirectDecodeBytes / (1024.0 * 1024.0), nr.paramSeals,
                             nr.paramSealBytes / (1024.0 * 1024.0), nr.resLayouts, nr.resBinds,
                             nr.resBindFails, nr.resRetains, nr.resRetainFails,
                             st.texRetireQueued, st.texRetireDestroyed, st.efbRetireQueued,
                             st.efbRetireDestroyed, st.texGenerations, st.retireWaitAll,
                             st.shutdownDrains, nr.frameCmds, nr.frameEnds,
                             nr.frameRecordFails, nr.frameExecFails, nr.rtSeals,
                             nr.rtPacketTargets, nr.rtClearTargets, nr.rtEfbTargets,
                             nr.rtSealFails, NativeRenderTarget::GetStats().attachmentsPublished,
                             NativeRenderTarget::GetStats().attachmentLookupHits,
                             NativeRenderTarget::GetStats().attachmentLookups,
                             NativeRenderTarget::GetStats().attachmentLookupMisses,
                             st.backendInits, st.backendInitFails, st.gxCompatDraws,
                             st.a87NativeIr, st.a87GxFallback, st.a87MissingIrSkip);
                }
            }
            if (clear)
            {
                const auto tc = clock::now();
                ClearEFB(sx, sy, sx + sw, sy + sh);
                s_a104CopyStats.clearCalls++;
                s_a104CopyStats.clearNs +=
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tc).count();
            }
            s_frame++;
            return;
        }
        // A4f/A7e: EFB → texture — seal params + guest dest RAM fingerprint at the boundary.
        {
            uint32_t tp = (ctl >> 3) & 0xF;
            uint32_t fmt = (tp >> 1) | ((tp & 1) << 3);
            NativeEfbCopyRequest req{};
            req.sx = sx;
            req.sy = sy;
            req.sw = sw;
            req.sh = sh;
            req.destKey = destAddr;
            req.fmt = fmt;
            req.intensity = (ctl >> 15) & 1;
            req.depthSrc = PixelFormat() == 3;
            req.half = half;
            req.gxFrame = s_frame;
            {
                // A106: dest-RAM fingerprint enables cross-frame EFB reuse when guest
                // RAM at dest is unchanged. TR1 outdoor seals fingerprints that never
                // match (a7mFresh fp=0); same-frame hits do not need a hash. Skipping
                // Hash64 leaves ramSize=0 ⇒ cross-frame miss (safe CPU-decode path).
                static const uint32_t bppTable[16] = {4, 8, 8, 16, 16, 16, 32, 8,
                                                     8, 8, 8, 16, 16, 16, 16, 16};
                const uint32_t tw = half ? (uint32_t)std::max(1, sw / 2) : (uint32_t)sw;
                const uint32_t th = half ? (uint32_t)std::max(1, sh / 2) : (uint32_t)sh;
                const uint32_t ramBytes =
                    std::max<uint32_t>(32u, tw * th * bppTable[fmt & 15u] / 8u);
                if (EfbDestHashSkipEnabled())
                {
                    req.ramSize = 0;
                    req.ramHash = 0;
                    req.hasRamFingerprint = false;
                    s_a104CopyStats.hashSkip++;
                }
                else
                {
                    const auto th0 = clock::now();
                    req.ramSize = ramBytes;
                    req.ramHash = Hash64(PhysPtr(destAddr), req.ramSize);
                    req.hasRamFingerprint = true;
                    s_a104CopyStats.hashCompute++;
                    s_a104CopyStats.hashNs +=
                        (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - th0)
                            .count();
                }
            }
            std::string copyErr;
            const auto te = clock::now();
            // A197: DX11-shaped — live EFB→tex → VkGx_CopyEfbToTexture (no Seal/Record).
            if (!VkGx_CopyEfbToTexture(req, copyErr))
                LOG_ERROR("vulkan gx efb-copy-to-texture failed: {}", copyErr);
            else
            {
                GfxNative_NoteA197DirectEfb();
                s_a104CopyStats.texCalls++;
                s_a104CopyStats.texNs +=
                    (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - te).count();
                Render_A140NoteTexStateChange();
            }
        }
        if (clear)
        {
            const auto tc = clock::now();
            ClearEFB(sx, sy, sx + sw, sy + sh);
            s_a104CopyStats.clearCalls++;
            s_a104CopyStats.clearNs +=
                (uint64_t)std::chrono::duration_cast<std::chrono::nanoseconds>(clock::now() - tc).count();
        }
        return;
    }
}


uint32_t EFB_Read32(uint32_t) { return 0; }
void EFB_Write32(uint32_t, uint32_t) {}
