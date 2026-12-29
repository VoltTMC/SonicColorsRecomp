// GX -> host renderer (D3D11 today; native Vulkan in A4b stages).
#include "../net/netplay.h"
#include "gx_state.h"
#include "gx_defer.h"
#include "gfx_backend.h"
#include "gfx_draw.h"
#include "native_render.h"
#include "dxbc_fixup.h"
#include "shadergen.h"
#include "shader_cache.h"
#include "texture_decode.h"
#include "vertex_loader.h"
#include "vk/vk_device.h"
#include "vk/vk_gx.h"
#include "gfx_diag.h"
#include "gfx_native.h"
#include "../render/native_bp.h"
#include "hires.h"
#include "../platform/window.h"
#include "../tas/tas.h"
#include "../debug/a2g_natural_trace.h"
#include "block_hash.h"
#include "flush_track.h"
#include <algorithm>
#include <memory>
#include <unordered_map>
#include <type_traits>
#include <string_view>
#include <thread>
#include <deque>
#include <condition_variable>
#include <atomic>
#include <mutex>
#include <d3d11_1.h>
#include <filesystem>
#include "../config.h"
#include "../perf.h"
#include "video.h"
#include "../kernel/memory.h"
#include "../log.h"
#include "../platform/platform.h"
#include "../platform/image.h"
#include "../ui/overlay.h"
#include "../debug/a1b_pose_capture.h"
#include "../debug/a1c_gx_capture.h"
#include "../debug/a2b_fifo_archive.h"
#include "../debug/a2c_scratch_replay.h"
#include "../debug/a3a_draw_attr.h"
#include "../debug/a3b_camera_interp.h"
#include "../debug/a3u_player_composite.h"
#include "../audio/music_mod.h"
#include "../input/gamepad.h"

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <d3dcompiler.h>
#include <fstream>
#include <format>
#include <unordered_map>
#include <vector>

// ------------------------------------------------------------------ constants / helpers
static constexpr int EFB_W = 640, EFB_H = 528;

static inline uint64_t Hash64(const void* data, size_t n, uint64_t seed = 0x9E3779B97F4A7C15ull)
{
    return ScalarHash64(data, n, seed);
}

template <typename K>
struct KeyHash
{
    size_t operator()(const K& k) const { return (size_t)Hash64(&k, sizeof(K)); }
};

// Compiled shaders are cached on disk (shadercache/ in the user directory, which is next
// to the exe on Windows), keyed by a hash of the generated source, so areas seen before do
// not stutter on compilation.
static std::filesystem::path s_shaderCacheDir;   // --precompile-shaders <dir>

static std::filesystem::path ShaderCacheDir()
{
    static std::filesystem::path dir;
    if (dir.empty())
    {
        if (!s_shaderCacheDir.empty()) dir = s_shaderCacheDir;
        else dir = Platform_UserDir() / "shadercache";
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
    }
    return dir;
}

// The cache that ships with the game, when it is somewhere else (read-only, next to the
// executable in the Linux AppImage); empty when it is the one above.
static const std::filesystem::path& ShippedShaderCacheDir()
{
    static std::filesystem::path dir = [] {
        std::filesystem::path d = Platform_ExeDir() / "shadercache";
        std::error_code ec;
        bool same = !s_shaderCacheDir.empty() || std::filesystem::equivalent(d, ShaderCacheDir(), ec) || !std::filesystem::is_directory(d, ec);
        return same ? std::filesystem::path() : d;
    }();
    return dir;
}

// Opens a cache file for reading: the user's cache, else the shipped one.
static FILE* OpenCacheFile(const std::filesystem::path& path)
{
    if (FILE* f = _wfopen(path.c_str(), L"rb")) return f;
    if (ShippedShaderCacheDir().empty()) return nullptr;
    return _wfopen((ShippedShaderCacheDir() / path.filename()).c_str(), L"rb");
}

static uint64_t ShaderSourceHash(const std::string& src) { return Hash64(src.data(), src.size(), 0x5ADE0001ull); }

static std::filesystem::path ShaderCachePath(const std::string& src, const char* target)
{
    uint64_t h = ShaderSourceHash(src);
    return ShaderCacheDir() / std::format("{}_{:016x}_{:x}.cso", target, h, src.size());
}

// The first few compile failures are logged with their source, later ones by message.
// Under Wine/Proton D3DCompile is a reimplementation (vkd3d-shader), which has rejected
// generated shaders before: every draw was skipped, a black screen with audio playing.
static std::atomic<int> s_shaderFailures{ 0 };
static void LogShaderFailure(const char* target, HRESULT hr, ID3DBlob* err, const std::string& src)
{
    int n = ++s_shaderFailures;
    const char* msg = err ? (const char*)err->GetBufferPointer() : "(no message)";
    if (n == 1)
        LOG_ERROR("shader compilation failed: draws that need the shader are skipped (missing graphics or a black screen)");
    if (n <= 3)
        LOG_ERROR("HLSL compile error {:08x} ({}):\n{}\n---- source ----\n{}", (uint32_t)hr, target, msg, src);
    else if (n <= 100)
        LOG_ERROR("HLSL compile error {:08x} ({}, failure {}): {}", (uint32_t)hr, target, n, msg);
}

// Wine's compiler declares pixel shader outputs before inputs, which DXVK 2.6.2 (Proton 10.0)
// mishandles with dual-source blending (wrong colours on blended draws). Microsoft's output is
// already in the other order and stays as it is. Applied to cached blobs too, for caches
// written by earlier versions under Wine.
static void FixDeclarationOrder(ID3DBlob* blob)
{
    static std::atomic<bool> logged{ false };
    if (FixDxbcDeclarationOrder(blob->GetBufferPointer(), blob->GetBufferSize()) && !logged.exchange(true))
        LOG_INFO("shader: moved pixel shader output declarations after the inputs (Wine compiler output, for DXVK)");
}

static ID3DBlob* CompileHLSL(const std::string& src, const char* target)
{
    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    std::filesystem::path cachePath = ShaderCachePath(src, target);
    if (FILE* f = OpenCacheFile(cachePath))
    {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n > 0 && SUCCEEDED(D3DCreateBlob((SIZE_T)n, &blob)) && fread(blob->GetBufferPointer(), 1, n, f) == (size_t)n)
        {
            fclose(f);
            FixDeclarationOrder(blob);
            scr_shader_cache_detail::NoteBlobDisk(true);
            return blob;
        }
        if (blob) { blob->Release(); blob = nullptr; }
        fclose(f);
    }
    scr_shader_cache_detail::NoteBlobDisk(false);
    HRESULT hr = D3DCompile(src.data(), src.size(), nullptr, nullptr, nullptr, "main", target,
                            D3DCOMPILE_OPTIMIZATION_LEVEL2 | D3DCOMPILE_IEEE_STRICTNESS, 0, &blob, &err);
    const bool vs = target[0] == 'v';
    if (FAILED(hr))
    {
        LogShaderFailure(target, hr, err, src);
        if (err) err->Release();
        scr_shader_cache_detail::NoteCompile(vs, false);
        return nullptr;
    }
    if (err) err->Release();
    FixDeclarationOrder(blob);
    if (FILE* f = _wfopen(cachePath.c_str(), L"wb"))
    {
        fwrite(blob->GetBufferPointer(), 1, blob->GetBufferSize(), f);
        fclose(f);
    }
    scr_shader_cache_detail::NoteCompile(vs, true);
    return blob;
}

static void RemoveCachedBlob(const std::string& src, const char* target)
{
    std::error_code ec;
    std::filesystem::remove(ShaderCachePath(src, target), ec);
}

static inline float AsFloat(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}

// ------------------------------------------------------------------ device objects
static bool s_ready = false;
static ID3D11Texture2D* s_efbColor = nullptr;
static ID3D11RenderTargetView* s_efbRTV = nullptr;
static ID3D11ShaderResourceView* s_efbSRV = nullptr;
static ID3D11Texture2D* s_efbDepth = nullptr;
static ID3D11DepthStencilView* s_efbDSV = nullptr;
static ID3D11ShaderResourceView* s_efbDepthSRV = nullptr;
static ID3D11Texture2D* s_efbColorCopy = nullptr;     // resolve target for sampling EFB during copies
static ID3D11ShaderResourceView* s_efbColorCopySRV = nullptr;
static ID3D11Texture2D* s_efbDepthCopy = nullptr;
static ID3D11ShaderResourceView* s_efbDepthCopySRV = nullptr;
// A2c/A2d scratch EFB (isolated replay target; never presented as game XFB)
static ID3D11Texture2D* s_scratchColor = nullptr;
static ID3D11RenderTargetView* s_scratchRTV = nullptr;
static ID3D11Texture2D* s_scratchDepth = nullptr;
static ID3D11DepthStencilView* s_scratchDSV = nullptr;
static bool s_replayIsolation = false;
static bool s_scratchSkipEfbTexCopy = false;  // A2g selftest: keep retained gens

// A3u: retained pre-player colour+depth (no Sonic pixels).
static constexpr int kA3uBgSlots = 4;
static ID3D11Texture2D* s_a3uBgColor[kA3uBgSlots]{};
static ID3D11Texture2D* s_a3uBgDepth[kA3uBgSlots]{};

// Incoming EFB snapshot ring (lossless GPU copies at pass entry).
static constexpr int kEfbInSlots = 4;
struct EfbInSlot
{
    ID3D11Texture2D* color = nullptr;
    ID3D11Texture2D* depth = nullptr;
    uint32_t colorHash = 0;
    uint32_t depthHash = 0;
    uint32_t w = 0, h = 0;
    int refs = 0;
    bool valid = false;
};
static EfbInSlot s_efbIn[kEfbInSlots];
static ID3D11InputLayout* s_layout = nullptr;
static ID3D11Buffer* s_vb = nullptr;
static ID3D11Buffer* s_ib = nullptr;
static ID3D11Buffer* s_vsCB = nullptr;
static ID3D11Buffer* s_psCB = nullptr;
static ID3D11Buffer* s_xfBuf = nullptr;
static ID3D11ShaderResourceView* s_xfSRV = nullptr;
static ID3D11VertexShader* s_quadVS = nullptr;
static ID3D11PixelShader* s_clearPS = nullptr;
static ID3D11PixelShader* s_copyPS = nullptr;
static ID3D11Buffer* s_utilCB = nullptr;
static ID3D11SamplerState* s_pointClamp = nullptr;
static ID3D11SamplerState* s_linearClamp = nullptr;
static ID3D11Texture2D* s_dummyTex = nullptr;
static ID3D11ShaderResourceView* s_dummySRV = nullptr;
static uint32_t s_vbCap = 0, s_ibCap = 0;
static int s_scale = 3;
static std::atomic<int> s_scaleLive{ 3 };
static std::atomic<int> s_scaleDropTo{ 0 };
static int s_lowUniqueWindows = 0;
static void ApplyPendingScaleDrop();

static std::unordered_map<VSKey, ID3D11VertexShader*, KeyHash<VSKey>> s_vsCache;
static std::unordered_map<PSKey, ID3D11PixelShader*, KeyHash<PSKey>> s_psCache;
extern bool g_asyncShaders;
static void StartShaderWorkers();
static void PreloadShaders();
static std::unordered_map<uint64_t, ID3D11BlendState*> s_blendCache;
static std::unordered_map<uint64_t, ID3D11DepthStencilState*> s_depthCache;
static std::unordered_map<uint64_t, ID3D11RasterizerState*> s_rasterCache;
static std::unordered_map<uint64_t, ID3D11SamplerState*> s_samplerCache;
static ID3DBlob* s_vsBlobForLayout = nullptr;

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
struct RetainedRun
{
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    uint32_t start = 0;
    uint32_t count = 0;
};
static RetainedRun s_ret;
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
// A5k: set by GX_ApplyIndexedXf around Render_Flush for origin counters / opt.
static bool s_flushFromIndexedXf = false;
// A3s mid-stage CPU timers (ns); reset via Render_MidProfReset.
static uint64_t s_midFlushNs = 0, s_midXfUploadNs = 0, s_midDrawDecodeNs = 0, s_midFlushPrepNs = 0;
static uint64_t s_midFlushCount = 0, s_midDrawCount = 0, s_midDrawIndexed = 0;
// SCR_FRAME_PROFILE: texture data hashed by GetTexture (once per texture per frame).
static uint64_t s_texHashBytes = 0, s_texHashN = 0, s_texHashNs = 0;

// Texture and EFB-copy RAM hashes are skipped when FlushTrack shows no cache flush or
// device write to the range since the last hash: the GPU only sees CPU writes after
// DCFlushRange / DCStoreRange, so unflushed RAM cannot have changed what it samples.
// SCR_TEX_HASH_SKIP=0 hashes every time; =2 hashes every time and logs any range whose
// bytes changed although FlushTrack saw no flush (the check that this skip is safe).
static int TexHashSkipMode()
{
    static const int mode = [] {
        const char* e = std::getenv("SCR_TEX_HASH_SKIP");
        const int m = (e && e[0] == '0') ? 0 : (e && e[0] == '2') ? 2 : 1;
        if (m != 1) LOG_INFO("tex-hash-skip: mode {} (SCR_TEX_HASH_SKIP)", m);
        return m;
    }();
    return mode;
}
static uint64_t s_texSkipN = 0, s_texSkipBytes = 0, s_texCheckN = 0, s_texCheckMiss = 0;
static void TexHashCheckNote(bool changed, const char* what, uint32_t addr, uint32_t size)
{
    s_texCheckN++;
    if (!changed) return;
    s_texCheckMiss++;
    if (s_texCheckMiss <= 32)
        LOG_WARN("tex-hash-check: {} {:08x} size {} changed with no flush or device write", what, addr, size);
}
static uint64_t s_frameFlushNs = 0, s_frameXfUploadNs = 0, s_frameFlushPrepNs = 0, s_frameDecodeNs = 0;
static uint64_t s_frameFlushCount = 0, s_frameDrawIndexed = 0;
static int s_midProf = -1;
static int s_submitProf = -1;
static int s_frameProf = -1;
// A3s/A3t: skip redundant D3D11 binds across consecutive Flush() calls.
static ID3D11VertexShader* s_boundVS = nullptr;
static ID3D11PixelShader* s_boundPS = nullptr;
static Topo s_boundTopo = Topo::Invalid;
static uint32_t s_boundCull = ~0u;
static uint32_t s_boundUsedMaps = ~0u;
static ID3D11ShaderResourceView* s_boundSrvs[8]{};
static ID3D11SamplerState* s_boundSamps[8]{};
static float s_boundVp[4] = { -1, -1, -1, -1 };
static int s_boundScissor[4] = { -1, -1, -1, -1 };
static ID3D11BlendState* s_boundBlend = nullptr;
static ID3D11DepthStencilState* s_boundDepth = nullptr;
static ID3D11RenderTargetView* s_boundRtv = nullptr;
static ID3D11DepthStencilView* s_boundDsv = nullptr;
static ID3D11InputLayout* s_boundLayout = nullptr;
// VB/IB stay bound at offset 0; draws select their range with DrawIndexed's start
// index and base vertex instead of rebinding at a new offset every Flush.
static ID3D11Buffer* s_boundVb = nullptr;
static ID3D11Buffer* s_boundIb = nullptr;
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
static ID3D11Query* s_midDj[2]{}, *s_midTs0[2]{}, *s_midTs1[2]{};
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
    // Frame profile keeps the whole-flush timer. Per-draw submit clocks were
    // ~1 ms of the heavy gap and are not needed for that total.
    return s_submitProf != 0 || MidProfOn();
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
    s_boundVb = s_boundIb = nullptr;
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

// Bumped by BP 0x66. GetTexture trusts a hash taken earlier in the same GX frame only
// while this is unchanged: the game invalidates after rewriting a texture in RAM, and
// may draw it again before the next XFB copy.
static uint32_t s_texInvalGen = 1;

void Render_InvalidateTextureCache()
{
    // BP 0x66 TX_INVALTAGS: drop sampler/fingerprint bind cache so the next draw
    // re-resolves textures, and make GetTexture re-hash RAM before reusing an entry.
    s_texFpValid = false;
    s_texInvalGen++;
    InvalidateHostBindCache();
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
struct TexEntry
{
    ID3D11Texture2D* tex = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;   // EFB copy targets only
    uint32_t w = 0, h = 0;
    uint64_t hash = 0;
    uint32_t lastFrame = 0;
    bool efbCopy = false;
    uint64_t ramHash = 0;    // RAM content hash when an EFB copy was made
    uint32_t hashedFrame = ~0u;   // frame in which `hash` was last verified
    uint32_t ramSize = 0;
    uint64_t dataHash = 0;        // CI textures: hash of the index data alone
    uint32_t dataHashFrame = ~0u;
    // s_texInvalGen when hashedFrame / dataHashFrame were set. The same-frame reuse of
    // a hash also needs no BP 0x66 (texture invalidate) since.
    uint32_t hashedGen = 0;
    uint32_t dataHashGen = 0;
    // FlushTrack epoch taken just before `dataHash` (texture data) or `ramHash` (EFB copy
    // destination) was computed; 0 = none. See TexHashSkipMode.
    uint64_t dataEpoch = 0;
    uint64_t ramEpoch = 0;
    bool hiresPending = false;    // drawing the original while its HD replacement loads
    // A2g: EFB-copy generation / cross-frame lifetime
    uint64_t efbGenId = 0;
    uint32_t createFrame = ~0u;   // s_frame when this GPU copy was produced
    uint64_t createXfb = 0;
    uint64_t createSim = 0;       // Perf_GuestFrameIndex at production
};
static std::unordered_map<uint64_t, TexEntry> s_texCache;   // key: addr | fmt | w | h
static std::unordered_map<uint32_t, TexEntry> s_efbCopiesLive;     // live game path
static std::unordered_map<uint32_t, TexEntry> s_efbCopiesScratch;  // isolation-only (A2g retain)
static uint64_t s_efbCopyGenCounter = 1;
static uint32_t s_frame = 0;

static std::unordered_map<uint32_t, TexEntry>& EfbCopyMap()
{
    return s_replayIsolation ? s_efbCopiesScratch : s_efbCopiesLive;
}

// Match A2b CanonGuestEa so archive dest keys hit the same map entries.
static uint32_t EfbCopyKey(uint32_t ea)
{
    if (!ea) return 0;
    const uint32_t hi = ea >> 28;
    if (hi == 0x8 || hi == 0x9 || hi == 0xC || hi == 0xD)
        return ea;
    return 0x80000000u | (ea & 0x1FFFFFFFu);
}
static std::vector<uint32_t> s_decodeBuf;

static void ReleaseTex(TexEntry& e)
{
    if (e.rtv) e.rtv->Release();
    if (e.srv) e.srv->Release();
    if (e.tex) e.tex->Release();
    e.rtv = nullptr;
    e.srv = nullptr;
    e.tex = nullptr;
}

// The HD texture pack switch (hotkey or settings), followed at frame boundaries. GX thread.
static bool s_texturePackOn = false;

static void SetTexturePack(bool on)
{
    static bool scanned = false;
    s_texturePackOn = on;
    if (on && !scanned)
    {
        scanned = true;
        HiRes_Init(g_config.texturePackDir);
    }
    else
        HiRes_SetActive(on);
}

static void ApplyTexturePackToggle()
{
    const bool on = g_config.texturePack;
    if (on == s_texturePackOn) return;
    SetTexturePack(on);
    for (auto& kv : s_texCache)
    {
        TexEntry& e = kv.second;
        // On: originals ask for their replacement at the next use. Off: replacements (a view
        // without a texture of our own) are dropped, so the original is decoded again.
        e.hiresPending = HiRes_Enabled() && e.tex;
        if (!on && !e.tex) ReleaseTex(e);
    }
    InvalidateHostBindCache();   // it compares view pointers, which may be reused
    LOG_INFO("texture pack: switched {}", on ? "on" : "off");
    Overlay_Toast(!on ? "HD textures: off" : HiRes_Enabled() ? "HD textures: on" : "HD textures: on (no pack found)");
}

static void CreateTexture(TexEntry& e, uint32_t w, uint32_t h, uint32_t levels, const uint32_t* const* data, bool renderTarget)
{
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w;
    td.Height = h;
    td.MipLevels = levels;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (renderTarget ? D3D11_BIND_RENDER_TARGET : 0);
    std::vector<D3D11_SUBRESOURCE_DATA> init(levels);
    uint32_t lw = w, lh = h;
    for (uint32_t i = 0; i < levels; i++)
    {
        if (data)
        {
            init[i].pSysMem = data[i];
            init[i].SysMemPitch = lw * 4;
        }
        lw = std::max(1u, lw / 2);
        lh = std::max(1u, lh / 2);
    }
    g_device->CreateTexture2D(&td, data ? init.data() : nullptr, &e.tex);
    g_device->CreateShaderResourceView(e.tex, nullptr, &e.srv);
    if (renderTarget && e.tex)
        g_device->CreateRenderTargetView(e.tex, nullptr, &e.rtv);
    e.w = w;
    e.h = h;
}

// ------------------------------------------------------------------ init
static const char* kQuadHLSL = R"(
cbuffer U : register(b0) { float4 rect; float4 uv; float4 color; float4 params; int4 iparams; };
struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
V vsmain(uint id : SV_VertexID)
{
    float2 t = float2(id & 1, id >> 1);
    V o;
    o.pos = float4(lerp(rect.x, rect.z, t.x), lerp(rect.y, rect.w, t.y), params.x, 1);
    o.uv = lerp(uv.xy, uv.zw, t);
    return o;
}
float4 psclear(V i) : SV_Target { return color; }
Texture2D src : register(t0);
Texture2D<float> srcDepth : register(t1);
SamplerState smp : register(s0);
float4 pscopy(V i) : SV_Target
{
    // iparams.x: format, iparams.y: intensity, iparams.z: depth source, iparams.w: half-scale box filter
    float4 c;
    if (iparams.z != 0)
    {
        float d = srcDepth.SampleLevel(smp, i.uv, 0);
        // Depth is stored as gx_z / 2^24 (the vertex shader, clears and per-pixel
        // depth all divide by 16777216). Scaling by 2^24 - 1 read every value back
        // one step low, so a Z8L/Z16 copy disagreed with what was drawn.
        uint z = min((uint)(saturate(d) * 16777216.0), 16777215u);
        float h = ((z >> 16) & 0xFF) / 255.0, m = ((z >> 8) & 0xFF) / 255.0, l = (z & 0xFF) / 255.0;
        c = float4(h, m, l, h);
        switch (iparams.x)
        {
        case 0: case 1: case 8: c = float4(h, h, h, h); break;          // Z4 / Z8 (high)
        case 9: c = float4(m, m, m, m); break;                           // Z8M
        case 10: c = float4(l, l, l, l); break;                          // Z8L
        case 3: c = float4(m, m, m, h); break;                           // Z16 (RA8 layout)
        case 11: case 12: c = float4(m, l, l, m); break;                 // Z16L
        default: c = float4(h, m, l, 1.0); break;                        // Z24X8
        }
        return c;
    }
    int n = (int)color.x;
    if (n > 1)
    {
        // color.x is how many internal-resolution texels belong in this native
        // output pixel (2*scale for a half-scale copy, scale for a bloom pyramid
        // copy). params.zw = one native pixel in UV, params.y = internal scale.
        // SampleLevel: the loop is not uniform.
        float s = max(params.y, 1.0);
        float2 texel = params.zw / s;
        float2 start = i.uv - texel * ((float)n * 0.5) + texel * 0.5;
        float4 acc = 0;
        [loop]
        for (int y = 0; y < 16; y++)
        {
            if (y >= n) break;
            [loop]
            for (int x = 0; x < 16; x++)
            {
                if (x >= n) break;
                acc += src.SampleLevel(smp, start + texel * float2(x, y), 0);
            }
        }
        c = acc / (float)(n * n);
    }
    else
        c = src.Sample(smp, i.uv);
    if (iparams.y != 0)
    {
        // RGB -> Y (BT.601, studio range as on hardware)
        float y = dot(c.rgb, float3(0.257, 0.504, 0.098)) + 16.0 / 255.0;
        c.rgb = float3(y, y, y);
    }
    switch (iparams.x)
    {
    case 0: case 1: c = iparams.y ? float4(c.r, c.r, c.r, c.r) : float4(c.r, c.r, c.r, c.r); break;   // R4/R8 (I4/I8)
    case 2: case 3: c = float4(c.r, c.r, c.r, c.a); break;   // RA4 / RA8 (IA4/IA8)
    case 4: c.a = 1.0; break;                                 // RGB565
    case 7: c = float4(c.a, c.a, c.a, c.a); break;           // A8
    case 8: c = float4(c.r, c.r, c.r, c.r); break;           // R8
    case 9: c = float4(c.g, c.g, c.g, c.g); break;           // G8
    case 10: c = float4(c.b, c.b, c.b, c.b); break;          // B8
    case 11: c = float4(c.r, c.r, c.r, c.g); break;          // RG8
    case 12: c = float4(c.g, c.g, c.g, c.b); break;          // GB8
    default: break;
    }
    return c;
}
)";

static bool InitDevice()
{
    s_scale = g_videoConfig.internalScale;
    s_scaleLive.store(s_scale, std::memory_order_relaxed);
    // EFB color
    D3D11_TEXTURE2D_DESC td{};
    td.Width = EFB_W * s_scale;
    td.Height = EFB_H * s_scale;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    g_device->CreateTexture2D(&td, nullptr, &s_efbColor);
    g_device->CreateRenderTargetView(s_efbColor, nullptr, &s_efbRTV);
    g_device->CreateShaderResourceView(s_efbColor, nullptr, &s_efbSRV);
    // EFB depth
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    g_device->CreateTexture2D(&td, nullptr, &s_efbDepth);
    D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    g_device->CreateDepthStencilView(s_efbDepth, &dsv, &s_efbDSV);
    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R32_FLOAT;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    g_device->CreateShaderResourceView(s_efbDepth, &srvd, &s_efbDepthSRV);
    // s_efbColorCopy / s_efbDepthCopy are created on first use by the replay-isolation
    // EFB copy path (EnsureEfbCopySources); the live path samples the EFB directly.

    // input layout from a representative vertex shader
    VSKey k{};
    k.components = VC_NRM | VC_COL0 | VC_COL1;
    std::string vsrc = GenerateVertexShader(k);
    s_vsBlobForLayout = CompileHLSL(vsrc, "vs_5_0");
    if (!s_vsBlobForLayout) return false;
    D3D11_INPUT_ELEMENT_DESC ie[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(HostVertex, pos), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(HostVertex, nrm), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BINORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(HostVertex, bin), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TANGENT", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(HostVertex, tan), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(HostVertex, col[0]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(HostVertex, col[1]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[0]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[1]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 2, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[2]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 3, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[3]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 4, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[4]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 5, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[5]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 6, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[6]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "TEXCOORD", 7, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(HostVertex, tex[7]), D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "BLENDINDICES", 0, DXGI_FORMAT_R32G32B32_UINT, 0, offsetof(HostVertex, mtx), D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    if (FAILED(g_device->CreateInputLayout(ie, _countof(ie), s_vsBlobForLayout->GetBufferPointer(), s_vsBlobForLayout->GetBufferSize(), &s_layout)))
    {
        LOG_ERROR("CreateInputLayout failed");
        return false;
    }

    D3D11_BUFFER_DESC bd{};
    bd.Usage = D3D11_USAGE_DYNAMIC;
    bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    bd.ByteWidth = (sizeof(VSConstants) + 15) & ~15u;
    g_device->CreateBuffer(&bd, nullptr, &s_vsCB);
    bd.ByteWidth = (sizeof(PSConstants) + 15) & ~15u;
    g_device->CreateBuffer(&bd, nullptr, &s_psCB);
    bd.ByteWidth = 80;
    g_device->CreateBuffer(&bd, nullptr, &s_utilCB);

    // XF memory buffer (0x680 floats). Dynamic: it changes between draws, and
    // UpdateSubresource on a DEFAULT buffer that queued draws still read makes the
    // driver version it (and can make DXVK end the render pass for the transfer).
    D3D11_BUFFER_DESC xb{};
    xb.ByteWidth = 0x680 * 4;
    xb.Usage = D3D11_USAGE_DYNAMIC;
    xb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    xb.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    g_device->CreateBuffer(&xb, nullptr, &s_xfBuf);
    D3D11_SHADER_RESOURCE_VIEW_DESC xs{};
    xs.Format = DXGI_FORMAT_R32_FLOAT;
    xs.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
    xs.Buffer.NumElements = 0x680;
    g_device->CreateShaderResourceView(s_xfBuf, &xs, &s_xfSRV);

    auto cvs = [&](const char* entry, const char* target) -> ID3DBlob* {
        ID3DBlob* b = nullptr; ID3DBlob* e = nullptr;
        if (FAILED(D3DCompile(kQuadHLSL, strlen(kQuadHLSL), nullptr, nullptr, nullptr, entry, target, 0, 0, &b, &e)))
        {
            LOG_ERROR("util shader: {}", e ? (const char*)e->GetBufferPointer() : "?");
            return nullptr;
        }
        return b;
    };
    ID3DBlob* b = cvs("vsmain", "vs_5_0");
    if (!b) return false;
    g_device->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_quadVS);
    b->Release();
    b = cvs("psclear", "ps_5_0");
    if (!b) return false;
    g_device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_clearPS);
    b->Release();
    b = cvs("pscopy", "ps_5_0");
    if (!b) return false;
    g_device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &s_copyPS);
    b->Release();

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    g_device->CreateSamplerState(&sd, &s_pointClamp);
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    g_device->CreateSamplerState(&sd, &s_linearClamp);

    uint32_t white = 0xFFFFFFFF;
    D3D11_TEXTURE2D_DESC dt{};
    dt.Width = dt.Height = 1;
    dt.MipLevels = dt.ArraySize = 1;
    dt.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    dt.SampleDesc.Count = 1;
    dt.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA di{ &white, 4, 4 };
    g_device->CreateTexture2D(&dt, &di, &s_dummyTex);
    g_device->CreateShaderResourceView(s_dummyTex, nullptr, &s_dummySRV);

    float clear[4] = { 0, 0, 0, 0 };
    g_ctx->ClearRenderTargetView(s_efbRTV, clear);
    g_ctx->ClearDepthStencilView(s_efbDSV, D3D11_CLEAR_DEPTH, 1.0f, 0);
    return true;
}

void Renderer_Init()
{
    const GfxBackendKind backend = Gfx_SelectedBackend();
    LOG_INFO("renderer backend: {} (A202 default=d3d11; vulkan only with SCR_ALLOW_VULKAN=1)",
             Gfx_BackendName(backend));
    if (backend == GfxBackendKind::Vulkan)
    {
        // Native Vulkan GX — primary path. Failures abort; D3D11 is never auto-selected.
        if (!Window_Create(g_videoConfig.windowWidth, g_videoConfig.windowHeight, g_videoConfig.fullscreen))
            FATAL("renderer=vulkan: window create failed (no D3D11 fallback)");
        VkInitOptions vopt{};
        vopt.windowHandle = Window_Handle();
        vopt.vsync = g_videoConfig.vsync;
        vopt.allowTearing = !g_videoConfig.vsync;
        if (const char* pref = std::getenv("SCR_VK_DEVICE"))
            vopt.preferDevice = pref;
        else if (!g_config.gpuAdapter.empty() && g_config.gpuAdapter.rfind("luid:", 0) != 0)
            vopt.preferDevice = g_config.gpuAdapter; // non-LUID name substring (A6f)
        if (const char* v = std::getenv("SCR_VK_VALIDATION"))
            if (v[0] && v[0] != '0') vopt.enableValidation = true;
        std::string err;
        if (!Vk_Init(vopt, err))
            FATAL("renderer=vulkan: Vk_Init failed (no D3D11 fallback): {}", err);
        VkGxInitOptions gopt{};
        gopt.efbScale = g_videoConfig.internalScale;
        if (!VkGx_Init(gopt, err))
            FATAL("renderer=vulkan: VkGx_Init failed (no D3D11 fallback): {}", err);
        s_scale = g_videoConfig.internalScale;
        s_scaleLive.store(s_scale, std::memory_order_relaxed);
        // A6f: wire launcher settings — overlay, texture-pack scan (decode still D3D-only).
        Overlay_InitVulkan(Window_Handle());
        if (g_config.texturePack) SetTexturePack(true);
        g_asyncShaders = g_config.asyncShaders;
        s_ready = true;
        LOG_INFO("renderer=vulkan: GX path active on '{}' (D3D11 not initialised; overlay={})",
                 Vk_SelectedDeviceName(), Overlay_Ready() ? "ok" : "off");
        return;
    }
    if (!Video_Init()) FATAL("renderer=d3d11: video init failed");
    if (!InitDevice()) FATAL("renderer=d3d11: device init failed");
    if (g_config.texturePack) SetTexturePack(true);
    g_asyncShaders = g_config.asyncShaders;
    StartShaderWorkers();
    PreloadShaders();
    s_ready = true;
}

// ------------------------------------------------------------------ state -> keys
// A191 skips the g_gx.bp mirror; D3D11 must read authoritative NativeBP.
static uint32_t BP(uint32_t r) { return NativeBP::Reg(r); }

static VSKey s_cachedVsKey{};
static PSKey s_cachedPsKey{};

static void BuildVSKey(VSKey& k)
{
    if (!GxDefer_VsKeyNeedsRebuild(s_batchComponents))
    {
        k = s_cachedVsKey;
        return;
    }
    memset(&k, 0, sizeof(k));
    k.components = s_batchComponents;
    // The field is 4 bits but hardware has 8 texgens; the shader indexes texMtxInfo[8]
    // and TEXCOORD8 is clipPos, so an out-of-spec count must not reach the generator.
    k.numTexGens = std::min<uint32_t>(BP(0x00) & 15, 8u);
    k.numColorChans = (BP(0x00) >> 4) & 7;
    k.dualTex = g_gx.xfregs[XF_DUALTEX] & 1;
    for (uint32_t i = 0; i < k.numTexGens && i < 8; i++)
    {
        k.texMtxInfo[i] = g_gx.xfregs[XF_TEXMTXINFO + i] & 0x3FFFE;
        if (k.dualTex) k.postMtxInfo[i] = g_gx.xfregs[XF_POSTMTXINFO + i] & 0x13F;
    }
    for (int c = 0; c < 4; c++) k.chan[c] = g_gx.xfregs[XF_COLOR0CNTRL + (c >> 1) + (c & 1) * 2] & 0x7FFF;
    // order: color0, color1, alpha0, alpha1
    k.chan[0] = g_gx.xfregs[XF_COLOR0CNTRL] & 0x7FFF;
    k.chan[1] = g_gx.xfregs[XF_COLOR1CNTRL] & 0x7FFF;
    k.chan[2] = g_gx.xfregs[XF_ALPHA0CNTRL] & 0x7FFF;
    k.chan[3] = g_gx.xfregs[XF_ALPHA1CNTRL] & 0x7FFF;
    // lighting details only matter when lighting is enabled
    for (int c = 0; c < 4; c++)
        if (!(k.chan[c] & 2)) k.chan[c] &= 0x41;
    s_cachedVsKey = k;
    GxDefer_NoteVsKeyBuilt(s_batchComponents);
}

static uint32_t PixelFormat() { return BP(0x43) & 7; }

static void BuildPSKey(PSKey& k)
{
    if (!GxDefer_PsKeyNeedsRebuild())
    {
        k = s_cachedPsKey;
        return;
    }
    memset(&k, 0, sizeof(k));
    uint32_t gen = BP(0x00);
    k.numTexGens = std::min<uint32_t>(gen & 15, 8u);   // 8 texgens on hardware
    k.numTevStages = ((gen >> 10) & 15) + 1;
    k.numIndStages = std::min<uint32_t>((gen >> 16) & 7, 4u);   // 4 indirect stages (IREF, indScale)
    for (uint32_t i = 0; i < k.numTevStages; i++)
    {
        k.colorComb[i] = BP(0xC0 + 2 * i) & 0xFFFFFF;
        k.alphaComb[i] = BP(0xC1 + 2 * i) & 0xFFFFFF;
        k.tevInd[i] = BP(0x10 + i) & 0x1FFFFF;
    }
    for (uint32_t i = 0; i < 8; i++)
    {
        k.tevOrder[i] = (i * 2 < k.numTevStages) ? BP(0x28 + i) & 0xFFFFFF : 0;
        k.ksel[i] = BP(0xF6 + i) & 0xFFFFFF;
    }
    k.indOrder = k.numIndStages ? BP(0x27) & 0xFFFFFF : 0;
    uint32_t af = BP(0xF3);
    k.alphaFunc = ((af >> 16) & 7) | (((af >> 19) & 7) << 3) | (((af >> 22) & 3) << 6);
    {
        static int s_noA = -1;
        if (s_noA < 0)
        {
            const char* e = std::getenv("SCR_A4I_NO_ALPHA_TEST");
            s_noA = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        // Always/Always AND → never discard (comp0=7,comp1=7,logic=0).
        if (s_noA) k.alphaFunc = 7 | (7 << 3) | (0 << 6);
    }
    k.zTexType = (BP(0xF5) & 3) | (((BP(0xF5) >> 2) & 3) << 2);
    uint32_t fogc = BP(0xF1);
    uint32_t fsel = (fogc >> 21) & 7;
    k.fogType = fsel | (((fogc >> 20) & 1) << 3) | (((BP(0xE8) >> 10) & 1) << 4);
    if (fsel < 2) k.fogType = 0;
    // A4i probe: SCR_A4I_NO_FOG=1 disables fog in PSKey (both backends share BuildPSKey).
    {
        static int s_noFog = -1;
        if (s_noFog < 0)
        {
            const char* e = std::getenv("SCR_A4I_NO_FOG");
            s_noFog = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (s_noFog) k.fogType = 0;
    }
    // A4k: opt-in fog-mode histogram for TR1 outdoor sign-off (SCR_A4K_FOG_STATS=1).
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
            s_fogHist[k.fogType & 31]++;
            s_fogDraws++;
            if (g_framesPresented >= 1800 && g_framesPresented != s_lastLogFrame &&
                (g_framesPresented % 300) == 0)
            {
                s_lastLogFrame = g_framesPresented;
                // Top 4 fogType keys by count.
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
    k.pixelFormat = PixelFormat();
    k.dstAlphaEnable = (BP(0x42) >> 8) & 1;
    bool zEnable = BP(0x40) & 1;
    k.perPixelDepth = ((k.zTexType >> 2) & 3) != 0 && zEnable ? 1 : 0;
    s_cachedPsKey = k;
    GxDefer_NotePsKeyBuilt();
}

// ------------------------------------------------------------------ shader cache
// New shaders compile on worker threads; until one is ready, draws that need it are
// skipped (as Dolphin's asynchronous mode does) instead of stalling the GX thread for
// tens of milliseconds per shader, which hitched the game and its audio when entering
// new areas. Shaders already on disk load synchronously (fast), and every key ever
// seen is remembered so the whole set is created at startup.
static ID3DBlob* LoadCachedBlob(const std::string& src, const char* target)
{
    std::filesystem::path cachePath = ShaderCachePath(src, target);
    ID3DBlob* blob = nullptr;
    if (FILE* f = OpenCacheFile(cachePath))
    {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fseek(f, 0, SEEK_SET);
        if (n <= 0 || FAILED(D3DCreateBlob((SIZE_T)n, &blob)) || fread(blob->GetBufferPointer(), 1, n, f) != (size_t)n)
        {
            if (blob) blob->Release();
            blob = nullptr;
        }
        fclose(f);
    }
    return blob;
}

template <typename K>
static void RememberKey(const char* file, const K& k)
{
    std::filesystem::path p = ShaderCacheDir() / file;
    if (FILE* f = _wfopen(p.c_str(), L"ab")) { fwrite(&k, sizeof(K), 1, f); fclose(f); }
    const bool vs = std::strstr(file, "vs_") != nullptr;
    scr_shader_cache_detail::NoteKey(vs);
    // A3w collection: also append under collect/<area>_*.bin for coverage merges.
    if (ShaderCache_CollectEnabled())
    {
        std::error_code ec;
        const auto colDir = ShaderCacheDir() / "collect";
        std::filesystem::create_directories(colDir, ec);
        const char* area = ShaderCache_CollectArea();
        const auto col = colDir / std::format("{}_{}", area && area[0] ? area : "default", file);
        if (FILE* f = _wfopen(col.c_str(), L"ab"))
        {
            fwrite(&k, sizeof(K), 1, f);
            fclose(f);
        }
    }
}

template <typename S>
static S* CreateFromBlob(ID3DBlob* b, const std::string& src)
{
    S* sh = nullptr;
    HRESULT hr;
    constexpr bool vs = std::is_same_v<S, ID3D11VertexShader>;
    // Named in the crash report if the driver's shader compiler faults.
    scr_shader_cache_detail::NoteDriverShader(vs, ShaderSourceHash(src), (uint32_t)src.size());
    if constexpr (vs) hr = g_device->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &sh);
    else hr = g_device->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, &sh);
    if (FAILED(hr))
    {
        scr_shader_cache_detail::NoteCreate(vs, false);
        static std::atomic<int> n{ 0 };
        if (n++ < 20)
            LOG_ERROR("Create{}Shader failed {:08x} ({} bytes of bytecode)", vs ? "Vertex" : "Pixel",
                      (uint32_t)hr, b->GetBufferSize());
        return nullptr;
    }
    scr_shader_cache_detail::NoteCreate(vs, true);
    return sh;
}

// One host shader per distinct source. Many keys generate the same source (they differ in
// register bits the generator ignores, mostly KSEL): the shipped list has 6793 pixel keys for
// 395 shaders. Creating one per key gave the driver the same bytecode ~17 times over at startup.
// Used only by the thread that owns s_vsCache / s_psCache.
struct SourceId
{
    uint64_t hash;
    uint64_t size;
    bool operator==(const SourceId& o) const { return hash == o.hash && size == o.size; }
};
static SourceId SourceIdOf(const std::string& src) { return { ShaderSourceHash(src), src.size() }; }

template <typename K, typename S>
struct SharedShaders
{
    std::unordered_map<SourceId, S*, KeyHash<SourceId>> made;                   // nullptr: failed
    std::unordered_map<SourceId, std::vector<K>, KeyHash<SourceId>> compiling;  // keys waiting for it
};
static SharedShaders<VSKey, ID3D11VertexShader> s_vsShared;
static SharedShaders<PSKey, ID3D11PixelShader> s_psShared;
template <typename K>
static auto& Shared()
{
    if constexpr (std::is_same_v<K, VSKey>) return s_vsShared;
    else return s_psShared;
}

struct CompileJob { bool vs; std::string src; SourceId id; };
struct CompileDone { bool vs; SourceId id; ID3D11DeviceChild* shader; };
static std::mutex s_compileMutex;
static std::condition_variable s_compileCv;
static std::deque<CompileJob> s_compileJobs;
static std::vector<CompileDone> s_compileDone;
static std::atomic<int> s_compilePending{ 0 };
bool g_asyncShaders = true;
// A3z: startup PreloadShaders() is on by default. Disable for diagnostics
// (SCR_SHADER_PRELOAD=0 or --no-shader-preload). Offline --precompile-shaders unchanged.
bool g_shaderPreload = true;

static void CompileWorker()
{
    Thread_SetPriority(ThreadPriority::BelowNormal);
    for (;;)
    {
        CompileJob j;
        {
            std::unique_lock lk(s_compileMutex);
            s_compileCv.wait(lk, [] { return !s_compileJobs.empty(); });
            j = std::move(s_compileJobs.front());
            s_compileJobs.pop_front();
        }
        ID3D11DeviceChild* sh = nullptr;
        if (ID3DBlob* b = CompileHLSL(j.src, j.vs ? "vs_5_0" : "ps_5_0"))
        {
            if (j.vs) sh = CreateFromBlob<ID3D11VertexShader>(b, j.src);
            else sh = CreateFromBlob<ID3D11PixelShader>(b, j.src);
            b->Release();
        }
        std::lock_guard lk(s_compileMutex);
        s_compileDone.push_back({ j.vs, j.id, sh });
    }
}

// Hands a compiled shader to every key that was waiting for its source.
template <typename K, typename S>
static void FinishCompile(std::unordered_map<K, S*, KeyHash<K>>& cache, const SourceId& id, S* sh)
{
    auto& shared = Shared<K>();
    shared.made[id] = sh;
    if (auto it = shared.compiling.find(id); it != shared.compiling.end())
    {
        for (const K& k : it->second) cache[k] = sh;
        shared.compiling.erase(it);
    }
}

static void CollectCompiledShaders()
{
    if (s_compilePending.load() == 0) return;
    std::vector<CompileDone> done;
    {
        std::lock_guard lk(s_compileMutex);
        done.swap(s_compileDone);
    }
    for (auto& d : done)
    {
        if (d.vs) FinishCompile(s_vsCache, d.id, (ID3D11VertexShader*)d.shader);
        else FinishCompile(s_psCache, d.id, (ID3D11PixelShader*)d.shader);
        s_compilePending--;
    }
}

static void StartShaderWorkers()
{
    unsigned n = std::clamp<unsigned>(std::thread::hardware_concurrency() / 2, 1, 6);
    for (unsigned i = 0; i < n; i++) std::thread(CompileWorker).detach();
}

// Returns false if the source was already being compiled: the key just waits for it too.
template <typename K>
static bool QueueCompile(bool vs, std::string src, const K& k)
{
    const SourceId id = SourceIdOf(src);
    std::vector<K>& waiting = Shared<K>().compiling[id];
    waiting.push_back(k);
    if (waiting.size() > 1) return false;
    CompileJob j{ vs, std::move(src), id };
    s_compilePending++;
    scr_shader_cache_detail::NoteQueued(vs);
    {
        std::lock_guard lk(s_compileMutex);
        s_compileJobs.push_back(std::move(j));
    }
    s_compileCv.notify_one();
    return true;
}

static void WriteCacheManifest(uint32_t vsKeys, uint32_t psKeys)
{
    ShaderCacheManifest m{};
    m.schemaVersion = kScrShaderCacheSchema;
    std::snprintf(m.gameId, sizeof(m.gameId), "%s", kScrShaderGameId);
    std::snprintf(m.gameRev, sizeof(m.gameRev), "%s", kScrShaderGameRev);
    std::snprintf(m.generatorId, sizeof(m.generatorId), "%s", kScrShaderGeneratorId);
    std::snprintf(m.api, sizeof(m.api), "d3d11");
    std::snprintf(m.vsTarget, sizeof(m.vsTarget), "vs_5_0");
    std::snprintf(m.psTarget, sizeof(m.psTarget), "ps_5_0");
    m.vsKeyBytes = (uint32_t)sizeof(VSKey);
    m.psKeyBytes = (uint32_t)sizeof(PSKey);
    m.vsKeyCount = vsKeys;
    m.psKeyCount = psKeys;
    m.portableDxbc = 1;
    m.deviceSpecificPipelines = 0;
    uint32_t cso = 0;
    std::error_code ec;
    for (auto& e : std::filesystem::directory_iterator(ShaderCacheDir(), ec))
        if (e.is_regular_file() && e.path().extension() == ".cso") cso++;
    m.csoCount = cso;
    if (ShaderCache_WriteManifest(ShaderCacheDir().string(), m))
        LOG_INFO("shader cache: wrote manifest.json (schema={} gen={} vsKeys={} psKeys={} cso={})",
                 m.schemaVersion, m.generatorId, m.vsKeyCount, m.psKeyCount, m.csoCount);
}

static void CheckCacheManifestOnStartup()
{
    ShaderCacheManifest m{};
    std::string usedDir = ShaderCacheDir().string();
    if (!ShaderCache_ReadManifest(usedDir, m))
    {
        if (!ShippedShaderCacheDir().empty())
        {
            usedDir = ShippedShaderCacheDir().string();
            (void)ShaderCache_ReadManifest(usedDir, m);
        }
    }
    if (m.schemaVersion == 0 || m.generatorId[0] == '\0')
    {
        // Missing or stub manifest — not an error; runtime compile remains available.
        scr_shader_cache_detail::NoteManifest(false, false);
        LOG_INFO("shader cache: no packaged/user manifest at {} (or {}); "
                 "runtime HLSL→DXBC fallback enabled",
                 ShaderCacheDir().string(),
                 ShippedShaderCacheDir().empty() ? "(no shipped dir)" : ShippedShaderCacheDir().string());
        return;
    }
    const bool ok =
        ShaderCache_ManifestCompatible(m, (uint32_t)sizeof(VSKey), (uint32_t)sizeof(PSKey));
    scr_shader_cache_detail::NoteManifest(ok, !ok);
    if (!ok)
        LOG_WARN("shader cache: manifest incompatible at {} (schema={} gen={} vsKeyB={} psKeyB={}); "
                 "falling back to per-blob source-hash load + runtime compile",
                 usedDir, m.schemaVersion, m.generatorId, m.vsKeyBytes, m.psKeyBytes);
    else
        LOG_INFO("shader cache: manifest OK at {} ({} DXBC files recorded, gen={})",
                 usedDir, m.csoCount, m.generatorId);
}

// Creates every distinct shader recorded in shadercache/*_keys.bin and returns how many. Those
// whose blob is missing (the generator changed, or a fresh key list) compile in the background.
template <typename K, typename S>
static int PreloadKind(const char* file, std::unordered_map<K, S*, KeyHash<K>>& cache, std::string (*gen)(const K&), const char* target)
{
    std::filesystem::path p = ShaderCacheDir() / file;
    std::vector<K> keys;
    bool any = false;
    for (const std::filesystem::path& dir : { ShaderCacheDir(), ShippedShaderCacheDir() })
    {
        FILE* f = dir.empty() ? nullptr : _wfopen((dir / file).c_str(), L"rb");
        if (!f) continue;
        any = true;
        K k;
        while (fread(&k, sizeof(K), 1, f) == 1)
            if (!cache.count(k)) { cache[k] = nullptr; keys.push_back(k); }
        fclose(f);
    }
    if (!any) return 0;
    int n = 0, queued = 0;
    auto& shared = Shared<K>();
    for (auto& key : keys)
    {
        std::string src = gen(key);
        const SourceId id = SourceIdOf(src);
        if (auto made = shared.made.find(id); made != shared.made.end()) { cache[key] = made->second; continue; }
        if (auto w = shared.compiling.find(id); w != shared.compiling.end()) { w->second.push_back(key); continue; }
        ID3DBlob* b = LoadCachedBlob(src, target);
        if (!b)
        {
            if (g_asyncShaders) queued += QueueCompile(std::is_same_v<S, ID3D11VertexShader>, std::move(src), key);
            else cache.erase(key);   // compiled on first use
            continue;
        }
        S* sh = CreateFromBlob<S>(b, src);
        b->Release();
        if (!sh)
        {
            // A cached blob the device rejected. Leave it out of the map and
            // compile from source, or GetShader would return null forever.
            RemoveCachedBlob(src, target);
            if (g_asyncShaders) queued += QueueCompile(std::is_same_v<S, ID3D11VertexShader>, std::move(src), key);
            else cache.erase(key);
            continue;
        }
        cache[key] = shared.made[id] = sh;
        n++;
    }
    if (queued) LOG_INFO("shader cache: compiling {} {} shaders without a cached blob in the background", queued, target);
    if (FILE* o = _wfopen(p.c_str(), L"wb"))   // rewrite without duplicates
    {
        for (auto& kv : cache) fwrite(&kv.first, sizeof(K), 1, o);
        fclose(o);
    }
    return n;
}

static void PreloadShaders()
{
    // Env wins for one-shot diagnostics without restarting config.
    if (const char* e = std::getenv("SCR_SHADER_PRELOAD"))
        if (e[0] == '0') g_shaderPreload = false;

    if (!g_shaderPreload)
    {
        LOG_INFO("shader cache: startup preload disabled (SCR_SHADER_PRELOAD=0 / --no-shader-preload); "
                 "runtime compile fallback remains enabled");
        CheckCacheManifestOnStartup();
        return;
    }

    const uint64_t t0 = Platform_PerfCounter();
    CheckCacheManifestOnStartup();
    int nv = PreloadKind("vs_keys.bin", s_vsCache, &GenerateVertexShader, "vs_5_0");
    int np = PreloadKind("ps_keys.bin", s_psCache, &GeneratePixelShader, "ps_5_0");
    scr_shader_cache_detail::NotePreload((uint32_t)nv, (uint32_t)np);
    scr_shader_cache_detail::NoteInMemory((uint32_t)s_vsCache.size(), (uint32_t)s_psCache.size());
    const uint64_t freq = Platform_PerfFrequency();
    const double ms =
        (freq && t0) ? (double)(Platform_PerfCounter() - t0) * 1000.0 / (double)freq : 0.0;
    if (nv || np)
        LOG_INFO("shader cache: preloaded {} vertex and {} pixel shaders for {} + {} keys in {:.1f} ms "
                 "(runtime fallback on for misses)",
                 nv, np, s_vsCache.size(), s_psCache.size(), ms);
    else
        LOG_INFO("shader cache: no key lists / no DXBC blobs preloaded ({:.1f} ms); "
                 "runtime HLSL→DXBC fallback enabled",
                 ms);
    // Refresh portable manifest after key dedupe rewrite (device PSOs still not shipped).
    if (nv || np)
        WriteCacheManifest((uint32_t)s_vsCache.size(), (uint32_t)s_psCache.size());
}

// --precompile-shaders <dir>: compiles every key in <dir>/*_keys.bin that has no blob yet,
// with no window or device. Packages ship this cache, so players never depend on the
// system's HLSL compiler for the shaders it covers (Wine's differs from Microsoft's).
template <typename K>
static int PrecompileKind(const char* file, std::string (*gen)(const K&), const char* target, int& compiled)
{
    std::filesystem::path p = ShaderCacheDir() / file;
    std::vector<K> keys;
    if (FILE* f = _wfopen(p.c_str(), L"rb"))
    {
        std::unordered_map<K, int, KeyHash<K>> seen;
        K k;
        while (fread(&k, sizeof(K), 1, f) == 1)
            if (seen.emplace(k, 0).second) keys.push_back(k);
        fclose(f);
    }
    // many keys generate the same source (fields the generator ignores)
    std::vector<std::string> sources;
    {
        std::unordered_map<std::string, int> seen;
        for (auto& k : keys)
            if (std::string src = gen(k); seen.emplace(src, 0).second) sources.push_back(std::move(src));
    }
    std::atomic<size_t> next{ 0 };
    std::atomic<int> done{ 0 }, failed{ 0 };
    auto work = [&] {
        for (size_t i; (i = next++) < sources.size();)
        {
            if (ID3DBlob* b = LoadCachedBlob(sources[i], target)) { b->Release(); continue; }
            if (ID3DBlob* b = CompileHLSL(sources[i], target)) { b->Release(); done++; }
            else failed++;
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency()); t++) pool.emplace_back(work);
    for (auto& t : pool) t.join();
    LOG_INFO("{}: {} keys, {} shaders, {} compiled, {} failed", file, keys.size(), sources.size(), done.load(), failed.load());
    if (FILE* o = _wfopen(p.c_str(), L"wb"))   // rewrite without duplicates
    {
        fwrite(keys.data(), sizeof(K), keys.size(), o);
        fclose(o);
    }
    compiled += done;
    return failed;
}

// --check-shader-cache <dir>: read-only packaging gate. Every key must have a blob for the source
// this build generates, and blobs must come from Microsoft's compiler: v0.5.7 shipped vkd3d-shader
// ones, and Intel's HD 4600 driver crashed in its shader compiler while they were preloaded.
template <typename K>
static int CheckKind(const char* file, std::string (*gen)(const K&), const char* target)
{
    FILE* f = _wfopen((ShaderCacheDir() / file).c_str(), L"rb");
    if (!f) { LOG_ERROR("{}: missing", file); return 1; }
    std::unordered_map<SourceId, int, KeyHash<SourceId>> seen;
    int keys = 0, missing = 0, foreign = 0;
    K k;
    while (fread(&k, sizeof(K), 1, f) == 1)
    {
        keys++;
        const std::string src = gen(k);
        if (!seen.emplace(SourceIdOf(src), 0).second) continue;
        ID3DBlob* b = LoadCachedBlob(src, target);
        if (!b) { missing++; continue; }
        const std::string_view code((const char*)b->GetBufferPointer(), b->GetBufferSize());
        if (code.find("Microsoft (R) HLSL Shader Compiler") == code.npos) foreign++;
        b->Release();
    }
    fclose(f);
    LOG_INFO("{}: {} keys, {} shaders, {} missing, {} not from Microsoft's compiler", file, keys, seen.size(), missing, foreign);
    return missing + foreign + (keys == 0);
}

int Renderer_CheckShaderCache(const std::string& dir)
{
    s_shaderCacheDir = dir;
    int bad = CheckKind<VSKey>("vs_keys.bin", &GenerateVertexShader, "vs_5_0") +
              CheckKind<PSKey>("ps_keys.bin", &GeneratePixelShader, "ps_5_0");
    ShaderCacheManifest m{};
    if (!ShaderCache_ReadManifest(dir, m) || !ShaderCache_ManifestCompatible(m, (uint32_t)sizeof(VSKey), (uint32_t)sizeof(PSKey)))
    {
        LOG_ERROR("manifest.json: missing or not for {}", kScrShaderGeneratorId);
        bad++;
    }
    if (bad) LOG_ERROR("shader cache {} is stale or not shippable: rebuild it with tools/build_shadercache.sh", dir);
    else LOG_INFO("shader cache {}: OK", dir);
    return bad;
}

int Renderer_PrecompileShaders(const std::string& dir)
{
    s_shaderCacheDir = dir;
    int compiled = 0;
    int failed = PrecompileKind<VSKey>("vs_keys.bin", &GenerateVertexShader, "vs_5_0", compiled) +
                 PrecompileKind<PSKey>("ps_keys.bin", &GeneratePixelShader, "ps_5_0", compiled);
    LOG_INFO("shader cache {}: {} shaders compiled, {} failed", ShaderCacheDir().string(), compiled, failed);
    auto countFile = [](const char* name, size_t keyBytes) -> uint32_t {
        FILE* f = _wfopen((ShaderCacheDir() / name).c_str(), L"rb");
        if (!f) return 0;
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fclose(f);
        return (n > 0 && keyBytes) ? (uint32_t)(n / (long)keyBytes) : 0;
    };
    WriteCacheManifest(countFile("vs_keys.bin", sizeof(VSKey)), countFile("ps_keys.bin", sizeof(PSKey)));
    return failed;
}

template <typename K, typename S>
static S* GetShader(const K& k, std::unordered_map<K, S*, KeyHash<K>>& cache, std::string (*gen)(const K&), const char* target,
                    const char* keyFile)
{
    constexpr bool vs = std::is_same_v<S, ID3D11VertexShader>;
    auto it = cache.find(k);
    if (it != cache.end())
    {
        if constexpr (vs) scr_shader_cache_detail::NoteVsMem(true);
        else scr_shader_cache_detail::NotePsMem(true);
        return it->second;   // nullptr while compiling (or failed)
    }
    if constexpr (vs) scr_shader_cache_detail::NoteVsMem(false);
    else scr_shader_cache_detail::NotePsMem(false);
    std::string src = gen(k);
    RememberKey(keyFile, k);
    auto& shared = Shared<K>();
    const SourceId id = SourceIdOf(src);
    if (auto made = shared.made.find(id); made != shared.made.end()) return cache[k] = made->second;
    if (auto w = shared.compiling.find(id); w != shared.compiling.end())
    {
        w->second.push_back(k);
        return cache[k] = nullptr;   // pending
    }
    if (ID3DBlob* b = LoadCachedBlob(src, target))
    {
        S* sh = CreateFromBlob<S>(b, src);
        b->Release();
        if (!sh)
            RemoveCachedBlob(src, target);
        else
        {
            cache[k] = shared.made[id] = sh;
            return sh;
        }
    }
    if (!g_asyncShaders)
    {
        S* sh = nullptr;
        if (ID3DBlob* b = CompileHLSL(src, target))
        {
            sh = CreateFromBlob<S>(b, src);
            b->Release();
        }
        cache[k] = shared.made[id] = sh;
        return sh;
    }
    cache[k] = nullptr;   // pending
    QueueCompile(vs, std::move(src), k);
    return nullptr;
}

static ID3D11VertexShader* GetVS(const VSKey& k)
{
    // consecutive draws usually share state: check the previous key before hashing
    static VSKey lastKey;
    static ID3D11VertexShader* lastVS = nullptr;
    if (lastVS && memcmp(&k, &lastKey, sizeof(k)) == 0)
    {
        scr_shader_cache_detail::NoteVsMem(true);
        return lastVS;
    }
    CollectCompiledShaders();
    ID3D11VertexShader* vs = GetShader(k, s_vsCache, &GenerateVertexShader, "vs_5_0", "vs_keys.bin");
    if (vs) { lastKey = k; lastVS = vs; }
    return vs;
}

static ID3D11PixelShader* GetPS(const PSKey& k)
{
    static PSKey lastKey;
    static ID3D11PixelShader* lastPS = nullptr;
    if (lastPS && memcmp(&k, &lastKey, sizeof(k)) == 0)
    {
        scr_shader_cache_detail::NotePsMem(true);
        return lastPS;
    }
    CollectCompiledShaders();
    ID3D11PixelShader* ps = GetShader(k, s_psCache, &GeneratePixelShader, "ps_5_0", "ps_keys.bin");
    if (ps) { lastKey = k; lastPS = ps; }
    return ps;
}

// ------------------------------------------------------------------ fixed function state
static ID3D11BlendState* GetBlendState()
{
    uint32_t bm = BP(0x41);
    {
        static std::unordered_map<uint32_t, int> seen;
        if (seen.size() < 20 && !seen.count(bm)) { seen[bm] = 1; LOG_DEBUG("blend mode {:06x} zmode {:02x} pe {:x}", bm, BP(0x40), BP(0x43)); }
    }
    uint32_t fmt = PixelFormat();
    bool hasAlpha = fmt == 1;   // RGBA6_Z24
    uint64_t key = (uint64_t)(bm & 0xFFFF) | ((uint64_t)hasAlpha << 16);
    auto it = s_blendCache.find(key);
    if (it != s_blendCache.end())
    {
        scr_shader_cache_detail::NoteBlend(true);
        return it->second;
    }
    scr_shader_cache_detail::NoteBlend(false);

    D3D11_BLEND_DESC d{};
    auto& rt = d.RenderTarget[0];
    bool enable = bm & 1;
    bool logic = (bm >> 1) & 1;
    uint32_t dstF = (bm >> 5) & 7, srcF = (bm >> 8) & 7;
    bool sub = (bm >> 11) & 1;
    uint32_t logicMode = (bm >> 12) & 15;
    rt.RenderTargetWriteMask = 0;
    if ((bm >> 3) & 1) rt.RenderTargetWriteMask |= D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (((bm >> 4) & 1) && hasAlpha) rt.RenderTargetWriteMask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
    auto srcColor = [&](uint32_t f) -> D3D11_BLEND {
        switch (f)
        {
        case 0: return D3D11_BLEND_ZERO;
        case 1: return D3D11_BLEND_ONE;
        case 2: return D3D11_BLEND_DEST_COLOR;
        case 3: return D3D11_BLEND_INV_DEST_COLOR;
        case 4: return D3D11_BLEND_SRC1_ALPHA;
        case 5: return D3D11_BLEND_INV_SRC1_ALPHA;
        case 6: return hasAlpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_ONE;
        default: return hasAlpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_ZERO;
        }
    };
    auto dstColor = [&](uint32_t f) -> D3D11_BLEND {
        switch (f)
        {
        case 0: return D3D11_BLEND_ZERO;
        case 1: return D3D11_BLEND_ONE;
        case 2: return D3D11_BLEND_SRC_COLOR;
        case 3: return D3D11_BLEND_INV_SRC_COLOR;
        case 4: return D3D11_BLEND_SRC1_ALPHA;
        case 5: return D3D11_BLEND_INV_SRC1_ALPHA;
        case 6: return hasAlpha ? D3D11_BLEND_DEST_ALPHA : D3D11_BLEND_ONE;
        default: return hasAlpha ? D3D11_BLEND_INV_DEST_ALPHA : D3D11_BLEND_ZERO;
        }
    };
    auto toAlpha = [](D3D11_BLEND b) -> D3D11_BLEND {
        switch (b)
        {
        case D3D11_BLEND_SRC_COLOR: return D3D11_BLEND_SRC_ALPHA;
        case D3D11_BLEND_INV_SRC_COLOR: return D3D11_BLEND_INV_SRC_ALPHA;
        case D3D11_BLEND_DEST_COLOR: return D3D11_BLEND_DEST_ALPHA;
        case D3D11_BLEND_INV_DEST_COLOR: return D3D11_BLEND_INV_DEST_ALPHA;
        default: return b;
        }
    };
    if (enable)
    {
        rt.BlendEnable = TRUE;
        if (sub)
        {
            rt.SrcBlend = rt.DestBlend = D3D11_BLEND_ONE;
            rt.BlendOp = D3D11_BLEND_OP_REV_SUBTRACT;
        }
        else
        {
            rt.SrcBlend = srcColor(srcF);
            rt.DestBlend = dstColor(dstF);
            rt.BlendOp = D3D11_BLEND_OP_ADD;
        }
        rt.SrcBlendAlpha = toAlpha(rt.SrcBlend);
        rt.DestBlendAlpha = toAlpha(rt.DestBlend);
        rt.BlendOpAlpha = rt.BlendOp;
    }
    else if (logic)
    {
        // Native logic ops (D3D11.1, UNORM targets); otherwise Dolphin's approximation
        static ID3D11Device1* dev1 = nullptr;
        static bool queried = false;
        if (!queried)
        {
            queried = true;
            D3D11_FEATURE_DATA_D3D11_OPTIONS opt{};
            if (SUCCEEDED(g_device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS, &opt, sizeof(opt))) && opt.OutputMergerLogicOp)
                g_device->QueryInterface(__uuidof(ID3D11Device1), (void**)&dev1);
        }
        if (dev1)
        {
            static const D3D11_LOGIC_OP kOps[16] = {
                D3D11_LOGIC_OP_CLEAR, D3D11_LOGIC_OP_AND, D3D11_LOGIC_OP_AND_REVERSE, D3D11_LOGIC_OP_COPY,
                D3D11_LOGIC_OP_AND_INVERTED, D3D11_LOGIC_OP_NOOP, D3D11_LOGIC_OP_XOR, D3D11_LOGIC_OP_OR,
                D3D11_LOGIC_OP_NOR, D3D11_LOGIC_OP_EQUIV, D3D11_LOGIC_OP_INVERT, D3D11_LOGIC_OP_OR_REVERSE,
                D3D11_LOGIC_OP_COPY_INVERTED, D3D11_LOGIC_OP_OR_INVERTED, D3D11_LOGIC_OP_NAND, D3D11_LOGIC_OP_SET,
            };
            D3D11_BLEND_DESC1 d1{};
            auto& r1 = d1.RenderTarget[0];
            r1.LogicOpEnable = TRUE;
            r1.LogicOp = kOps[logicMode];
            r1.SrcBlend = r1.SrcBlendAlpha = D3D11_BLEND_ONE;
            r1.DestBlend = r1.DestBlendAlpha = D3D11_BLEND_ZERO;
            r1.BlendOp = r1.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            r1.RenderTargetWriteMask = rt.RenderTargetWriteMask;
            ID3D11BlendState1* s1 = nullptr;
            if (SUCCEEDED(dev1->CreateBlendState1(&d1, &s1)))
            {
                s_blendCache[key] = s1;
                return s1;
            }
        }
        struct Approx { bool enable, sub; D3D11_BLEND src, dst; };
        static const Approx kApprox[16] = {
            { false, false, D3D11_BLEND_ONE, D3D11_BLEND_ZERO },                       // clear
            { true, false, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_ZERO },                 // and
            { true, true, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_COLOR },                // and reverse
            { false, false, D3D11_BLEND_ONE, D3D11_BLEND_ZERO },                       // copy
            { true, true, D3D11_BLEND_DEST_COLOR, D3D11_BLEND_ONE },                   // and inverted
            { true, false, D3D11_BLEND_ZERO, D3D11_BLEND_ONE },                        // noop
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_INV_SRC_COLOR },    // xor
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_ONE },              // or
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_INV_SRC_COLOR },    // nor
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_ZERO },             // equiv
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_ZERO },             // invert
            { true, false, D3D11_BLEND_ONE, D3D11_BLEND_INV_DEST_ALPHA },              // or reverse
            { false, false, D3D11_BLEND_ONE, D3D11_BLEND_ZERO },                       // copy inverted
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_ONE },              // or inverted
            { true, false, D3D11_BLEND_INV_DEST_COLOR, D3D11_BLEND_INV_SRC_COLOR },    // nand
            { false, false, D3D11_BLEND_ONE, D3D11_BLEND_ZERO },                       // set
        };
        const Approx& ap = kApprox[logicMode];
        if (ap.enable)
        {
            rt.BlendEnable = TRUE;
            rt.SrcBlend = ap.src;
            rt.DestBlend = ap.dst;
            rt.BlendOp = ap.sub ? D3D11_BLEND_OP_REV_SUBTRACT : D3D11_BLEND_OP_ADD;
            rt.SrcBlendAlpha = toAlpha(ap.src);
            rt.DestBlendAlpha = toAlpha(ap.dst);
            rt.BlendOpAlpha = rt.BlendOp;
        }
    }
    ID3D11BlendState* s = nullptr;
    g_device->CreateBlendState(&d, &s);
    s_blendCache[key] = s;
    return s;
}

int g_dbgNoDepth = 0, g_dbgNoCull = 0;
static ID3D11DepthStencilState* GetDepthState()
{
    uint32_t zm = BP(0x40) & 0x1F;
    if (g_dbgNoDepth) zm &= ~1u;
    auto it = s_depthCache.find(zm);
    if (it != s_depthCache.end())
    {
        scr_shader_cache_detail::NoteDepth(true);
        return it->second;
    }
    scr_shader_cache_detail::NoteDepth(false);
    D3D11_DEPTH_STENCIL_DESC d{};
    static const D3D11_COMPARISON_FUNC funcs[8] = {
        D3D11_COMPARISON_NEVER, D3D11_COMPARISON_LESS, D3D11_COMPARISON_EQUAL, D3D11_COMPARISON_LESS_EQUAL,
        D3D11_COMPARISON_GREATER, D3D11_COMPARISON_NOT_EQUAL, D3D11_COMPARISON_GREATER_EQUAL, D3D11_COMPARISON_ALWAYS,
    };
    if (zm & 1)
    {
        d.DepthEnable = TRUE;
        d.DepthFunc = funcs[(zm >> 1) & 7];
        d.DepthWriteMask = (zm & 0x10) ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
    }
    else
    {
        d.DepthEnable = FALSE;
        d.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
        d.DepthFunc = D3D11_COMPARISON_ALWAYS;
    }
    ID3D11DepthStencilState* s = nullptr;
    g_device->CreateDepthStencilState(&d, &s);
    s_depthCache[zm] = s;
    return s;
}

static ID3D11RasterizerState* GetRasterState(uint32_t cull)
{
    auto it = s_rasterCache.find(cull);
    if (it != s_rasterCache.end())
    {
        scr_shader_cache_detail::NoteRaster(true);
        return it->second;
    }
    scr_shader_cache_detail::NoteRaster(false);
    D3D11_RASTERIZER_DESC d{};
    d.FillMode = D3D11_FILL_SOLID;
    // GX: 1 = cull back (clockwise front), 2 = cull front
    d.CullMode = cull == 1 ? D3D11_CULL_BACK : cull == 2 ? D3D11_CULL_FRONT : D3D11_CULL_NONE;
    d.FrontCounterClockwise = FALSE;   // GX front faces are clockwise in screen space
    d.ScissorEnable = TRUE;
    d.DepthClipEnable = FALSE;
    ID3D11RasterizerState* s = nullptr;
    g_device->CreateRasterizerState(&d, &s);
    s_rasterCache[cull] = s;
    return s;
}

// Settings changed (anisotropy): samplers are recreated on next use. Render thread only.
void Renderer_ResetSamplers()
{
    if (VkGx_IsActive())
    {
        VkGx_ResetSamplers();
        return;
    }
    for (auto& kv : s_samplerCache)
        if (kv.second) kv.second->Release();
    s_samplerCache.clear();
}

// Sonic Colors builds bloom by copying the EFB down a 160x120, 80x60, 40x30, 20x15
// pyramid and adding those textures back with one-texel offsets. At internal
// scale N the same copy stored at N times that size keeps the bright object's
// silhouette, so the additive pass comes back as squares or lines.
static bool BloomPyramidSize(uint32_t w, uint32_t h)
{
    return (w == 160 && h == 120) || (w == 80 && h == 60) || (w == 40 && h == 30) || (w == 20 && h == 15);
}

static ID3D11SamplerState* GetSampler(uint32_t mode0, uint32_t mode1, bool hasMips)
{
    uint64_t key = (uint64_t)mode0 | ((uint64_t)mode1 << 32);
    if (!hasMips) key |= 1ull << 63;
    auto it = s_samplerCache.find(key);
    if (it != s_samplerCache.end()) return it->second;
    D3D11_SAMPLER_DESC d{};
    static const D3D11_TEXTURE_ADDRESS_MODE wrap[4] = { D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_MIRROR, D3D11_TEXTURE_ADDRESS_WRAP };
    d.AddressU = wrap[mode0 & 3];
    d.AddressV = wrap[(mode0 >> 2) & 3];
    d.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    bool magLinear = (mode0 >> 4) & 1;
    uint32_t minF = (mode0 >> 5) & 7;
    bool minLinear = minF >= 4;
    bool mipLinear = (minF & 3) == 2;
    bool useMips = hasMips && (minF & 3) != 0;
    int f = (minLinear ? 0x10 : 0) | (magLinear ? 0x4 : 0) | (mipLinear ? 0x1 : 0);
    d.Filter = (D3D11_FILTER)f;
    uint32_t aniso = 1u << ((mode0 >> 19) & 3);
    aniso = std::max<uint32_t>(aniso, (uint32_t)g_config.anisotropy);   // user override
    // Anisotropy only buys anything when mipmapping is active; forcing 16x on
    // non-mipped bilinear samples is pure fill-rate cost (especially at scale 3).
    if (aniso > 1 && useMips && minLinear && magLinear)
    {
        d.Filter = D3D11_FILTER_ANISOTROPIC;
        d.MaxAnisotropy = std::min(16u, aniso);
    }
    d.MipLODBias = (float)(int8_t)((mode0 >> 9) & 0xFF) / 32.0f;
    d.MinLOD = useMips ? (float)(mode1 & 0xFF) / 16.0f : 0.0f;
    d.MaxLOD = useMips ? (float)((mode1 >> 8) & 0xFF) / 16.0f : 0.0f;
    d.ComparisonFunc = D3D11_COMPARISON_NEVER;
    ID3D11SamplerState* s = nullptr;
    g_device->CreateSamplerState(&d, &s);
    s_samplerCache[key] = s;
    return s;
}

// ------------------------------------------------------------------ texture lookup
static uint32_t TexReg(int map, uint32_t base03, uint32_t base47)
{
    return map < 4 ? BP(base03 + map) : BP(base47 + (map - 4));
}

static bool Capturing();
static bool CaptureDraws();
static void CaptureLog(const std::string& line);
static void SaveTextureBMP(ID3D11Texture2D* tex, const char* path);

static ID3D11ShaderResourceView* GetTexture(int map, uint32_t* outW, uint32_t* outH, bool* hasMips, bool* outEfb = nullptr)
{
    uint32_t img0 = TexReg(map, 0x88, 0xA8);
    uint32_t img3 = TexReg(map, 0x94, 0xB4);
    uint32_t mode1 = TexReg(map, 0x84, 0xA4);
    uint32_t tlutReg = TexReg(map, 0x98, 0xB8);
    uint32_t w = (img0 & 0x3FF) + 1;
    uint32_t h = ((img0 >> 10) & 0x3FF) + 1;
    uint32_t fmt = (img0 >> 20) & 15;
    uint32_t addr = (img3 & 0x00FFFFFF) << 5;
    *outW = w;
    *outH = h;
    *hasMips = false;
    if (outEfb) *outEfb = false;

    // EFB copy at this address? Live and scratch maps are independent (A2g).
    auto& efbMap = EfbCopyMap();
    const uint32_t efbKey = EfbCopyKey(addr);
    auto ec = efbMap.find(efbKey);
    if (ec != efbMap.end())
    {
        TexEntry& e = ec->second;
        bool keep = e.srv && e.hashedFrame == s_frame;
        // The pyramid is sampled on a later frame than the copy. The image lives on
        // the GPU; guest RAM at that address is not it. A small camera move rewrites
        // those bytes, the hash misses, and the glow is replaced by a decode of RAM.
        const uint32_t bloomAge = (e.createFrame == ~0u || s_frame < e.createFrame) ? 1000u : s_frame - e.createFrame;
        if (e.srv && !keep && BloomPyramidSize(e.w, e.h) && bloomAge <= 3)
            keep = true;
        else if (e.srv && !keep && e.ramSize && HostBytesMapped(PhysPtr(addr), e.ramSize))
        {
            const int skipMode = TexHashSkipMode();
            const bool untouched = skipMode && e.ramEpoch &&
                                   !FlushTrack_RangeTouchedSince(addr, e.ramSize, e.ramEpoch);
            if (untouched && skipMode == 1)
            {
                keep = true;
                s_texSkipN++;
                s_texSkipBytes += e.ramSize;
            }
            else
            {
                const uint64_t ep = skipMode ? FlushTrack_Advance() : 0;
                keep = HashBlock(PhysPtr(addr), e.ramSize) == e.ramHash;
                if (untouched) TexHashCheckNote(!keep, "efb-copy", addr, e.ramSize);
                // Still the same bytes: later checks only need flushes after this one.
                if (keep) e.ramEpoch = ep;
            }
        }
        if (keep)
        {
            const bool crossFrame = (e.createFrame != ~0u && e.createFrame < s_frame);
            if (crossFrame && e.hashedFrame != s_frame && CaptureDraws())
                CaptureLog(std::format("  efbtex keep-crossframe ea={:08x} created gx frame {} now {}", addr, e.createFrame, s_frame));
            e.lastFrame = s_frame;
            e.hashedFrame = s_frame;
            if (!s_replayIsolation)
            {
                if (A2gNat_Enabled())
                    A2gNat_OnSample(efbKey, e.efbGenId, e.createFrame, e.createXfb, e.createSim,
                                    s_frame, Perf_XfbFrameIndex(), Perf_GuestFrameIndex());
                if (A2c_ClosureCaptureEnabled())
                    A2b_OnEfbCopySampled(efbKey, e.efbGenId, e.createFrame, e.createXfb, crossFrame);
            }
            if (outEfb) *outEfb = true;
            return e.srv;
        }
        if (CaptureDraws())
            CaptureLog(std::format("  efbtex DROP ea={:08x} {}x{} created gx frame {} hashed {} now {} (guest RAM at the copy changed)",
                                   addr, e.w, e.h, e.createFrame, e.hashedFrame, s_frame));
        if (!s_replayIsolation && A2gNat_Enabled())
            A2gNat_OnInvalidate(efbKey, e.efbGenId, e.lastFrame != ~0u && e.lastFrame != e.createFrame);
        ReleaseTex(e);
        efbMap.erase(ec);
    }

    uint32_t maxLod = ((mode1 >> 8) & 0xFF) >> 4;
    uint32_t levels = 1;
    uint32_t mode0 = TexReg(map, 0x80, 0xA0);
    if (((mode0 >> 5) & 3) != 0 && maxLod > 0)
    {
        uint32_t lw = w, lh = h;
        while (levels <= maxLod && (lw > 1 || lh > 1))
        {
            lw = std::max(1u, lw / 2);
            lh = std::max(1u, lh / 2);
            levels++;
        }
    }
    // total encoded size
    uint32_t total = 0;
    {
        uint32_t lw = w, lh = h;
        for (uint32_t i = 0; i < levels; i++)
        {
            total += GXTex_Size(fmt, lw, lh);
            lw = std::max(1u, lw / 2);
            lh = std::max(1u, lh / 2);
        }
    }
    const uint8_t* src = PhysPtr(addr);
    // The image address is guest data; texels running into unmapped memory would
    // fault the hash or decode. Draw with the dummy texture instead.
    if (!HostBytesMapped(src, total))
    {
        static int warned = 0;
        if (warned++ < 8)
            LOG_WARN("GX: texture {:08x} ({} bytes) is outside guest RAM, not sampled", addr, total);
        return nullptr;
    }
    bool isCI = fmt == TF_C4 || fmt == TF_C8 || fmt == TF_C14X2;
    if (A2c_ClosureCaptureEnabled() && !s_replayIsolation && total > 0)
    {
        A2c_OnTexture(addr, total, fmt, w, h, (tlutReg & 0x3FF) << 9,
                      isCI ? (fmt == TF_C4 ? 32u : fmt == TF_C8 ? 512u : 0x8000u) : 0u);
        if (isCI)
        {
            uint32_t ramAddr = (NativeBP::Reg(0x64) & 0xFFFFFF) << 5;
            uint32_t palSize = fmt == TF_C4 ? 32u : fmt == TF_C8 ? 512u : 0x8000u;
            if (ramAddr)
                A2c_OnTlutRam(ramAddr, palSize);
        }
    }
    uint64_t key0 = (uint64_t)addr | ((uint64_t)fmt << 32) | ((uint64_t)w << 36) | ((uint64_t)h << 47) | ((uint64_t)(levels > 1) << 58) | ((uint64_t)isCI << 59);
    if (!isCI && !Capturing())
    {
        auto fast = s_texCache.find(key0);
        if (fast != s_texCache.end() && fast->second.srv && fast->second.hashedFrame == s_frame &&
            fast->second.hashedGen == s_texInvalGen)
        {
            *hasMips = levels > 1;
            return fast->second.srv;
        }
    }
    uint32_t tlutOff = (tlutReg & 0x3FF) << 9;
    uint32_t tlutFmt = (tlutReg >> 10) & 3;
    uint32_t palSize = fmt == TF_C4 ? 32 : fmt == TF_C8 ? 512 : 0x8000;
    const uint8_t* pal = s_tmem + (tlutOff & (sizeof(s_tmem) - 1));
    TexEntry& e = s_texCache[key0];
    // the index data is verified once per frame; the palette (small) on every use
    uint64_t dataHash;
    const int skipMode = Capturing() ? 0 : TexHashSkipMode();
    const bool untouched = skipMode && e.srv && e.dataEpoch &&
                           !FlushTrack_RangeTouchedSince(addr, total, e.dataEpoch);
    if (isCI && e.dataHashFrame == s_frame && e.dataHashGen == s_texInvalGen && !Capturing())
        dataHash = e.dataHash;
    else if (untouched && skipMode == 1)
    {
        dataHash = e.dataHash;
        s_texSkipN++;
        s_texSkipBytes += total;
    }
    else
    {
        const uint64_t tHash = FrameProfOn() ? Platform_PerfCounter() : 0;
        // Advance before hashing: a flush during the hash counts for the next check.
        const uint64_t ep = skipMode ? FlushTrack_Advance() : 0;
        dataHash = HashBlock(src, total);
        if (untouched) TexHashCheckNote(dataHash != e.dataHash, "texture", addr, total);
        e.dataEpoch = ep;
        if (!isCI) e.dataHash = dataHash;
        if (tHash)
        {
            s_texHashBytes += total;
            s_texHashN++;
            const uint64_t freq = Platform_PerfFrequency();
            if (freq) s_texHashNs += (Platform_PerfCounter() - tHash) * 1000000000ull / freq;
        }
        if (isCI)
        {
            e.dataHash = dataHash;
            e.dataHashFrame = s_frame;
            e.dataHashGen = s_texInvalGen;
        }
    }
    uint64_t hash = dataHash;
    if (isCI) hash = Hash64(pal, std::min<uint32_t>(palSize, (uint32_t)sizeof(s_tmem) - (tlutOff & (sizeof(s_tmem) - 1))), hash) ^ tlutFmt;

    *hasMips = levels > 1;
    const uint32_t hdTOff = tlutOff & (sizeof(s_tmem) - 1);
    if (e.srv && e.hash == hash && !Capturing())
    {
        e.lastFrame = s_frame;
        e.hashedFrame = s_frame;
        e.hashedGen = s_texInvalGen;
        if (e.hiresPending)
        {
            // the replacement was still loading: swap it in once ready
            bool pending = false;
            if (ID3D11ShaderResourceView* hd = HiRes_Find(src, GXTex_Size(fmt, w, h), s_tmem + hdTOff, (uint32_t)sizeof(s_tmem) - hdTOff,
                                                          fmt, w, h, ((mode0 >> 5) & 3) != 0, &pending))
            {
                ReleaseTex(e);
                e.srv = hd;
                e.w = w;
                e.h = h;
            }
            e.hiresPending = pending;
        }
        return e.srv;
    }
    ReleaseTex(e);
    e.hiresPending = false;
    if (HiRes_Enabled() && !Capturing())
    {
        bool pending = false;
        if (ID3D11ShaderResourceView* hd = HiRes_Find(src, GXTex_Size(fmt, w, h), s_tmem + hdTOff, (uint32_t)sizeof(s_tmem) - hdTOff, fmt, w, h,
                                                      ((mode0 >> 5) & 3) != 0, &pending))
        {
            e.srv = hd;
            e.w = w;
            e.h = h;
            e.hash = hash;
            e.lastFrame = s_frame;
            e.hashedFrame = s_frame;
            e.hashedGen = s_texInvalGen;
            return e.srv;
        }
        e.hiresPending = pending;
    }
    std::vector<std::vector<uint32_t>> lv(levels);
    std::vector<const uint32_t*> ptrs(levels);
    uint32_t lw = w, lh = h, off = 0;
    for (uint32_t i = 0; i < levels; i++)
    {
        lv[i].resize(lw * lh);
        GXTex_Decode(lv[i].data(), src + off, lw, lh, fmt, pal, tlutFmt);
        ptrs[i] = lv[i].data();
        off += GXTex_Size(fmt, lw, lh);
        lw = std::max(1u, lw / 2);
        lh = std::max(1u, lh / 2);
    }
    CreateTexture(e, w, h, levels, ptrs.data(), false);
    if (g_dumpTextures)
    {
        uint32_t tOff = tlutOff & (sizeof(s_tmem) - 1);
        HiRes_Dump(src, GXTex_Size(fmt, w, h), s_tmem + tOff, (uint32_t)sizeof(s_tmem) - tOff, fmt, w, h, ((mode0 >> 5) & 3) != 0, lv[0].data());
    }
    if (Capturing())
    {
        char path[64];
        snprintf(path, sizeof(path), "tex_%08x_f%u.bmp", addr, fmt);
        FILE* f = fopen(path, "wb");
        if (f)
        {
            uint32_t rowBytes = w * 4, img = rowBytes * h;
            uint8_t hdr[54] = { 'B', 'M' };
            auto put32 = [&](int o, uint32_t v) { memcpy(hdr + o, &v, 4); };
            put32(2, 54 + img); put32(10, 54); put32(14, 40); put32(18, w); put32(22, h);
            hdr[26] = 1; hdr[28] = 32; put32(34, img);
            fwrite(hdr, 1, 54, f);
            for (int y = (int)h - 1; y >= 0; y--)
                for (uint32_t x = 0; x < w; x++)
                {
                    uint32_t c = lv[0][y * w + x];
                    uint8_t px[4] = { (uint8_t)(c >> 16), (uint8_t)(c >> 8), (uint8_t)c, (uint8_t)(c >> 24) };
                    fwrite(px, 1, 4, f);
                }
            fclose(f);
        }
    }
    {
        static int n = 0;
        if (n++ < 40) LOG_DEBUG("tex map{} addr={:08x} {}x{} fmt={} levels={} tlutfmt={}", map, addr, w, h, fmt, levels, tlutFmt);
    }
    e.hash = hash;
    e.lastFrame = s_frame;
    e.hashedFrame = s_frame;
    e.hashedGen = s_texInvalGen;
    return e.srv;
}

// ------------------------------------------------------------------ constants
static void FillVSConstants(VSConstants& c, float* flipX, float* flipY)
{
    memset(&c, 0, sizeof(c));
    const uint32_t* p = &g_gx.xfregs[XF_PROJECTION];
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
    col(g_gx.xfregs[XF_AMBIENT0], c.materials[0]);
    col(g_gx.xfregs[XF_AMBIENT1], c.materials[1]);
    col(g_gx.xfregs[XF_MATERIAL0], c.materials[2]);
    col(g_gx.xfregs[XF_MATERIAL1], c.materials[3]);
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
    if (const uint32_t t = BP(kBpHostTint))
    {
        c.tint[0] = (float)((t >> 16) & 0xFF) / 255.0f;
        c.tint[1] = (float)((t >> 8) & 0xFF) / 255.0f;
        c.tint[2] = (float)(t & 0xFF) / 255.0f;
        c.tint[3] = 1.0f;   // recolour strength (see the shader generators)
    }
}

int32_t g_tevKonst[4][4];
uint32_t g_framesPresented = 0;
uint32_t g_captureFrame = 0;     // frame number to log every draw of (0 = off)
static FILE* s_capture = nullptr;
// --capture <frame>: logs every draw, dumps every texture and bypasses the
// texture caches for that frame.
static bool Capturing() { return g_captureFrame && g_framesPresented + 1 == g_captureFrame; }
// F9 (SCR_GFX_DIAG_KEYS=1): logs draws and EFB copies of a few frames and leaves
// the caches alone, so a fault that comes from a cache stays in the capture.
static uint32_t s_diagCapFirst = 0, s_diagCapEnd = 0;
static bool CaptureDraws()
{
    if (Capturing()) return true;
    if (GfxDiag::g_captureReq.load(std::memory_order_relaxed))
    {
        const uint32_t n = GfxDiag::g_captureReq.exchange(0, std::memory_order_relaxed);
        s_diagCapFirst = g_framesPresented + 2;   // the next whole frame
        s_diagCapEnd = s_diagCapFirst + n;
    }
    const uint32_t f = g_framesPresented + 1;
    return s_diagCapEnd && f >= s_diagCapFirst && f < s_diagCapEnd;
}
static void CaptureLog(const std::string& line)
{
    if (!s_capture)
    {
        s_capture = fopen("capture.txt", "w");
        std::error_code ec;
        LOG_INFO("capture: writing {}", (std::filesystem::current_path(ec) / "capture.txt").string());
    }
    if (!s_capture) return;
    static uint32_t lastFrame = ~0u;
    if (lastFrame != g_framesPresented)
    {
        lastFrame = g_framesPresented;
        fprintf(s_capture, "=== frame %u (gx frame %u)\n", g_framesPresented + 1, s_frame);
    }
    fputs(line.c_str(), s_capture);
    fputc(10, s_capture);
    fflush(s_capture);
}

template <typename T>
static void UpdateCB(ID3D11Buffer* b, const T& data)
{
    GxStageRegion gxStageCb(kGxStageCbUp);
    D3D11_MAPPED_SUBRESOURCE m;
    const uint64_t t0 = SubmitProfOn() ? Platform_PerfCounter() : 0;
    g_ctx->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    memcpy(m.pData, &data, sizeof(T));
    g_ctx->Unmap(b, 0);
    if (SubmitProfOn())
    {
        s_submit.mapN++;
        s_submit.unmapN++;
        if (t0)
        {
            const uint64_t freq = Platform_PerfFrequency();
            if (freq) s_submit.mapNs += (Platform_PerfCounter() - t0) * 1000000000ull / freq;
        }
    }
}

// A3t: skip Map/Unmap when constant payload is byte-identical to last upload.
template <typename T>
static bool UpdateCBIfChanged(ID3D11Buffer* b, const T& data, T& last, bool& have)
{
    if (have && std::memcmp(&data, &last, sizeof(T)) == 0)
    {
        if (SubmitProfOn()) s_submit.cbSkipN++;
        if (SubmitProfOn()) s_submit.bindSkipped++;
        return false;
    }
    UpdateCB(b, data);
    last = data;
    have = true;
    if (SubmitProfOn()) s_submit.cbUploadN++;
    return true;
}

static UINT s_vbPos = 0, s_ibPos = 0;
static void EnsureBuffers(uint32_t vbytes, uint32_t ibytes)
{
    if (vbytes > s_vbCap)
    {
        if (s_vb) s_vb->Release();
        s_boundVb = nullptr;
        s_vbCap = std::max(vbytes, 32u << 20);
        s_vbPos = s_vbCap;   // force a discard on first use
        D3D11_BUFFER_DESC d{ s_vbCap, D3D11_USAGE_DYNAMIC, D3D11_BIND_VERTEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        g_device->CreateBuffer(&d, nullptr, &s_vb);
    }
    if (ibytes > s_ibCap)
    {
        if (s_ib) s_ib->Release();
        s_boundIb = nullptr;
        s_ibCap = std::max(ibytes, 8u << 20);
        s_ibPos = s_ibCap;
        D3D11_BUFFER_DESC d{ s_ibCap, D3D11_USAGE_DYNAMIC, D3D11_BIND_INDEX_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0 };
        g_device->CreateBuffer(&d, nullptr, &s_ib);
    }
}

static void Flush();

static void SetEFBTarget()
{
    ID3D11RenderTargetView* rtv = (s_replayIsolation && s_scratchRTV) ? s_scratchRTV : s_efbRTV;
    ID3D11DepthStencilView* dsv = (s_replayIsolation && s_scratchRTV) ? s_scratchDSV : s_efbDSV;
    if (rtv == s_boundRtv && dsv == s_boundDsv)
    {
        if (SubmitProfOn()) s_submit.bindSkipped++;
        return;
    }
    g_ctx->OMSetRenderTargets(1, &rtv, dsv);
    s_boundRtv = rtv;
    s_boundDsv = dsv;
    if (SubmitProfOn()) s_submit.bindCalls++;
}

void Render_SetReplayIsolation(bool on) { s_replayIsolation = on; }
bool Render_ReplayIsolationActive() { return s_replayIsolation; }
void Render_ForceXfDirty()
{
    s_xfDirty = true;
    s_xfDirtyBegin = 0;
    s_xfDirtyEnd = 0x680u;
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

void Render_TexHashTake(uint64_t& bytes, uint64_t& n, uint64_t& ns)
{
    bytes = s_texHashBytes;
    n = s_texHashN;
    ns = s_texHashNs;
    s_texHashBytes = s_texHashN = s_texHashNs = 0;
}

void Render_SubmitProfGet(RenderSubmitProf* out)
{
    if (out) *out = s_submit;
}

void Render_FrameProfGet(uint64_t* flushNs, uint64_t* xfUploadNs, uint64_t* flushPrepNs,
                         uint64_t* flushCount, uint64_t* drawIndexed, bool clear,
                         uint64_t* decodeNs)
{
    if (flushNs) *flushNs = s_frameFlushNs;
    if (xfUploadNs) *xfUploadNs = s_frameXfUploadNs;
    if (flushPrepNs) *flushPrepNs = s_frameFlushPrepNs;
    if (flushCount) *flushCount = s_frameFlushCount;
    if (drawIndexed) *drawIndexed = s_frameDrawIndexed;
    if (decodeNs) *decodeNs = s_frameDecodeNs;
    if (clear)
    {
        s_frameFlushNs = s_frameXfUploadNs = s_frameFlushPrepNs = s_frameDecodeNs = 0;
        s_frameFlushCount = s_frameDrawIndexed = 0;
    }
}

static void MidGpuEnsure()
{
    if (s_midDj[0]) return;
    if (!g_device) return;
    D3D11_QUERY_DESC qd{};
    for (int i = 0; i < 2; i++)
    {
        qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
        if (FAILED(g_device->CreateQuery(&qd, &s_midDj[i]))) return;
        qd.Query = D3D11_QUERY_TIMESTAMP;
        if (FAILED(g_device->CreateQuery(&qd, &s_midTs0[i]))) return;
        if (FAILED(g_device->CreateQuery(&qd, &s_midTs1[i]))) return;
    }
}

static void MidGpuTryResolve(int slot)
{
    if (!s_midGpuPending[slot] || !s_midDj[slot] || !g_ctx) return;
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
    UINT64 t0 = 0, t1 = 0;
    if (g_ctx->GetData(s_midDj[slot], &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
    if (g_ctx->GetData(s_midTs0[slot], &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
    if (g_ctx->GetData(s_midTs1[slot], &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
    s_midGpuPending[slot] = false;
    if (dj.Disjoint || !dj.Frequency || t1 < t0) return;
    s_midGpuNsLast = (uint64_t)((double)(t1 - t0) * 1.0e9 / (double)dj.Frequency);
}

void Render_MidGpuTimingBegin()
{
    if (!g_ctx) return;
    MidGpuEnsure();
    if (!s_midDj[0]) return;
    MidGpuTryResolve(s_midGpuW ^ 1);
    g_ctx->Begin(s_midDj[s_midGpuW]);
    g_ctx->End(s_midTs0[s_midGpuW]);
}

void Render_MidGpuTimingEnd()
{
    if (!g_ctx || !s_midDj[0]) return;
    g_ctx->End(s_midTs1[s_midGpuW]);
    g_ctx->End(s_midDj[s_midGpuW]);
    s_midGpuPending[s_midGpuW] = true;
    s_midGpuW ^= 1;
    MidGpuTryResolve(s_midGpuW);
}

uint64_t Render_MidGpuNsLast() { return s_midGpuNsLast; }

void Render_ResetHostDrawState()
{
    Flush();
    ClearVertexAccum();
    s_skip.clear();
    s_xfDirty = true;
    s_xfDirtyBegin = 0;
    s_xfDirtyEnd = 0x680u;
    s_xfGeneration++;
    s_batchComponents = 0;
    GxDefer_InvalidateAll("ResetHostDrawState");
    InvalidateHostBindCache();
}

uint8_t* Render_TmemPtr() { return s_tmem; }
size_t Render_TmemSize() { return sizeof(s_tmem); }

static void UnbindOMTargets()
{
    if (!g_ctx) return;
    ID3D11RenderTargetView* nullRtv = nullptr;
    g_ctx->OMSetRenderTargets(0, &nullRtv, nullptr);
    // A3x: OM unbind must invalidate A3t RTV/DSV cache or SetEFBTarget skips rebind.
    InvalidateHostBindCache();
}

static uint32_t HashTextureContents(ID3D11Texture2D* tex, bool everyPixel)
{
    if (!tex || !g_ctx) return 0;
    // Depth/color may be bound as DSV/RTV; unbind so CopyResource is well-defined.
    UnbindOMTargets();
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    // Depth is R32_TYPELESS — staging copy uses same typeless; map as bytes.
    ID3D11Texture2D* st = nullptr;
    if (FAILED(g_device->CreateTexture2D(&sd, nullptr, &st))) return 0;
    g_ctx->CopyResource(st, tex);
    D3D11_MAPPED_SUBRESOURCE m{};
    uint32_t h = 2166136261u;
    if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)))
    {
        // Hash only the active width×bpp region — ignore staging RowPitch padding.
        const uint32_t step = everyPixel ? 1u : 4u;
        const uint32_t bpp = 4u;
        for (uint32_t y = 0; y < d.Height; y += step)
        {
            const uint8_t* row = (const uint8_t*)m.pData + (size_t)y * m.RowPitch;
            for (uint32_t x = 0; x < d.Width; x += step)
            {
                const uint8_t* p = row + (size_t)x * bpp;
                h ^= p[0]; h *= 16777619u;
                h ^= p[1]; h *= 16777619u;
                h ^= p[2]; h *= 16777619u;
                h ^= p[3]; h *= 16777619u;
            }
        }
        g_ctx->Unmap(st, 0);
    }
    st->Release();
    return h ? h : 1u;
}

// Copies of the EFB for the replay-isolation EFB→texture path, whose scratch targets
// have no SRVs. Created on first use; the live path samples s_efbSRV / s_efbDepthSRV.
static bool EnsureEfbCopySources()
{
    if (s_efbColorCopySRV && s_efbDepthCopySRV) return true;
    if (!g_device || !s_efbColor || !s_efbDepth) return false;
    D3D11_TEXTURE2D_DESC td{};
    s_efbColor->GetDesc(&td);
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (!s_efbColorCopy && FAILED(g_device->CreateTexture2D(&td, nullptr, &s_efbColorCopy))) return false;
    if (!s_efbColorCopySRV && FAILED(g_device->CreateShaderResourceView(s_efbColorCopy, nullptr, &s_efbColorCopySRV)))
        return false;
    s_efbDepth->GetDesc(&td);   // R32_TYPELESS
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (!s_efbDepthCopy && FAILED(g_device->CreateTexture2D(&td, nullptr, &s_efbDepthCopy))) return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R32_FLOAT;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    if (!s_efbDepthCopySRV && FAILED(g_device->CreateShaderResourceView(s_efbDepthCopy, &srvd, &s_efbDepthCopySRV)))
        return false;
    return true;
}

static bool EnsureScratchTargets()
{
    if (!s_ready || !g_device || !s_efbColor || !s_efbDepth) return false;
    if (s_scratchColor) return true;
    D3D11_TEXTURE2D_DESC td{};
    s_efbColor->GetDesc(&td);
    if (FAILED(g_device->CreateTexture2D(&td, nullptr, &s_scratchColor))) return false;
    g_device->CreateRenderTargetView(s_scratchColor, nullptr, &s_scratchRTV);
    s_efbDepth->GetDesc(&td);
    if (FAILED(g_device->CreateTexture2D(&td, nullptr, &s_scratchDepth))) return false;
    D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
    s_efbDSV->GetDesc(&dsv);
    if (FAILED(g_device->CreateDepthStencilView(s_scratchDepth, &dsv, &s_scratchDSV)) || !s_scratchDSV)
    {
        LOG_ERROR("A2d: scratch DSV create failed — depth writes disabled");
        s_scratchDepth->Release();
        s_scratchDepth = nullptr;
        if (s_scratchRTV) { s_scratchRTV->Release(); s_scratchRTV = nullptr; }
        if (s_scratchColor) { s_scratchColor->Release(); s_scratchColor = nullptr; }
        return false;
    }
    return true;
}

static void DropReplayTexCaches(bool keepScratchEfbCopies)
{
    for (auto& kv : s_texCache)
        ReleaseTex(kv.second);
    s_texCache.clear();
    // Never touch live EFB copies during isolation teardown/setup.
    if (!keepScratchEfbCopies)
    {
        for (auto& kv : s_efbCopiesScratch)
            ReleaseTex(kv.second);
        s_efbCopiesScratch.clear();
    }
}

static bool EnsureEfbInSlot(int slot)
{
    if (slot < 0 || slot >= kEfbInSlots || !s_efbColor || !s_efbDepth) return false;
    EfbInSlot& s = s_efbIn[slot];
    if (s.color && s.depth) return true;
    // Match live EFB descs exactly so CopyResource is lossless.
    D3D11_TEXTURE2D_DESC td{};
    s_efbColor->GetDesc(&td);
    if (FAILED(g_device->CreateTexture2D(&td, nullptr, &s.color))) return false;
    s_efbDepth->GetDesc(&td);
    if (FAILED(g_device->CreateTexture2D(&td, nullptr, &s.depth)))
    {
        s.color->Release();
        s.color = nullptr;
        return false;
    }
    s.w = td.Width;
    s.h = td.Height;
    return true;
}

int Render_EfbIncomingCapture(uint32_t* outColorHash, uint32_t* outDepthHash,
                              uint32_t* outW, uint32_t* outH, bool hashContents)
{
    if (!s_ready || !g_ctx || !s_efbColor) return -1;
    Flush();
    // Prefer a free/unreferenced slot; else reuse lowest-ref.
    int slot = -1;
    for (int i = 0; i < kEfbInSlots; i++)
        if (s_efbIn[i].refs == 0)
        {
            slot = i;
            break;
        }
    if (slot < 0)
    {
        slot = 0;
        for (int i = 1; i < kEfbInSlots; i++)
            if (s_efbIn[i].refs < s_efbIn[slot].refs)
                slot = i;
        // Steal: force refs to 0 (callers must tolerate).
        s_efbIn[slot].refs = 0;
    }
    if (!EnsureEfbInSlot(slot)) return -1;
    EfbInSlot& s = s_efbIn[slot];
    g_ctx->CopyResource(s.color, s_efbColor);
    g_ctx->CopyResource(s.depth, s_efbDepth);
    // everyPixel=true so incoming hashes are comparable to live/scratch compare hashes.
    // A3p prod skips CPU readback hashing — slot GPU copies remain valid for replay seed.
    if (hashContents)
    {
        s.colorHash = HashTextureContents(s.color, true);
        s.depthHash = HashTextureContents(s.depth, true);
    }
    else
    {
        s.colorHash = 0;
        s.depthHash = 0;
    }
    D3D11_TEXTURE2D_DESC td{};
    s.color->GetDesc(&td);
    s.w = td.Width;
    s.h = td.Height;
    s.valid = true;
    s.refs = 1;
    if (outColorHash) *outColorHash = s.colorHash;
    if (outDepthHash) *outDepthHash = s.depthHash;
    if (outW) *outW = s.w;
    if (outH) *outH = s.h;
    return slot;
}

void Render_EfbIncomingAddRef(int slot)
{
    if (slot >= 0 && slot < kEfbInSlots && s_efbIn[slot].valid)
        s_efbIn[slot].refs++;
}

void Render_EfbIncomingRelease(int slot)
{
    if (slot < 0 || slot >= kEfbInSlots) return;
    if (s_efbIn[slot].refs > 0)
        s_efbIn[slot].refs--;
}

bool Render_EfbIncomingValid(int slot)
{
    return slot >= 0 && slot < kEfbInSlots && s_efbIn[slot].valid;
}

uint32_t Render_EfbIncomingColorHash(int slot)
{
    return Render_EfbIncomingValid(slot) ? s_efbIn[slot].colorHash : 0;
}

uint32_t Render_EfbIncomingDepthHash(int slot)
{
    return Render_EfbIncomingValid(slot) ? s_efbIn[slot].depthHash : 0;
}

bool Render_ScratchBeginFromIncoming(int incomingSlot, uint32_t* outW, uint32_t* outH)
{
    return Render_ScratchBeginFromIncomingEx(incomingSlot, false, outW, outH);
}

bool Render_ScratchBeginFromIncomingEx(int incomingSlot, bool retainScratchEfbCopies,
                                       uint32_t* outW, uint32_t* outH)
{
    if (!EnsureScratchTargets()) return false;
    if (!Render_EfbIncomingValid(incomingSlot)) return false;
    DropReplayTexCaches(retainScratchEfbCopies);
    Render_ResetHostDrawState();
    g_ctx->CopyResource(s_scratchColor, s_efbIn[incomingSlot].color);
    g_ctx->CopyResource(s_scratchDepth, s_efbIn[incomingSlot].depth);
    s_replayIsolation = true;
    SetEFBTarget();
    if (outW) *outW = s_efbIn[incomingSlot].w;
    if (outH) *outH = s_efbIn[incomingSlot].h;
    return true;
}

bool Render_ScratchBeginCleared(uint32_t* outW, uint32_t* outH)
{
    if (!EnsureScratchTargets()) return false;
    DropReplayTexCaches(false);
    Render_ResetHostDrawState();
    float clear[4] = { 0, 0, 0, 1 };
    g_ctx->ClearRenderTargetView(s_scratchRTV, clear);
    g_ctx->ClearDepthStencilView(s_scratchDSV, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
    s_replayIsolation = true;
    SetEFBTarget();
    const uint32_t w = EFB_W * s_scale, h = EFB_H * s_scale;
    if (outW) *outW = w;
    if (outH) *outH = h;
    return true;
}

bool Render_A3uCapturePrePlayer(int slot)
{
    if (!s_ready || !g_ctx || !g_device || !s_efbColor || !s_efbDepth) return false;
    if (slot < 0 || slot >= kA3uBgSlots) return false;
    D3D11_TEXTURE2D_DESC td{};
    s_efbColor->GetDesc(&td);
    if (!s_a3uBgColor[slot])
    {
        if (FAILED(g_device->CreateTexture2D(&td, nullptr, &s_a3uBgColor[slot]))) return false;
    }
    if (!s_a3uBgDepth[slot])
    {
        D3D11_TEXTURE2D_DESC dd{};
        s_efbDepth->GetDesc(&dd);
        if (FAILED(g_device->CreateTexture2D(&dd, nullptr, &s_a3uBgDepth[slot]))) return false;
    }
    UnbindOMTargets();
    InvalidateHostBindCache();
    g_ctx->CopyResource(s_a3uBgColor[slot], s_efbColor);
    g_ctx->CopyResource(s_a3uBgDepth[slot], s_efbDepth);
    SetEFBTarget();
    return true;
}

bool Render_A3uBeginScratchFromBg(int slot, uint32_t* outW, uint32_t* outH)
{
    if (slot < 0 || slot >= kA3uBgSlots || !s_a3uBgColor[slot] || !s_a3uBgDepth[slot]) return false;
    if (!EnsureScratchTargets()) return false;
    DropReplayTexCaches(false);
    Render_ResetHostDrawState();
    UnbindOMTargets();
    InvalidateHostBindCache();
    g_ctx->CopyResource(s_scratchColor, s_a3uBgColor[slot]);
    g_ctx->CopyResource(s_scratchDepth, s_a3uBgDepth[slot]);
    s_replayIsolation = true;
    SetEFBTarget();
    const uint32_t w = EFB_W * s_scale, h = EFB_H * s_scale;
    if (outW) *outW = w;
    if (outH) *outH = h;
    return true;
}

void Render_SetScratchSkipEfbTexCopy(bool skip) { s_scratchSkipEfbTexCopy = skip; }
bool Render_ScratchSkipEfbTexCopy() { return s_scratchSkipEfbTexCopy; }

void Render_ScratchDropEfbCopies()
{
    for (auto& kv : s_efbCopiesScratch)
        ReleaseTex(kv.second);
    s_efbCopiesScratch.clear();
}

uint32_t Render_ScratchEfbCopyCount()
{
    return (uint32_t)s_efbCopiesScratch.size();
}

bool Render_ScratchHasEfbCopy(uint32_t destAddr)
{
    return s_efbCopiesScratch.find(EfbCopyKey(destAddr)) != s_efbCopiesScratch.end();
}

uint64_t Render_ScratchEfbCopyGen(uint32_t destAddr)
{
    auto it = s_efbCopiesScratch.find(EfbCopyKey(destAddr));
    return it == s_efbCopiesScratch.end() ? 0 : it->second.efbGenId;
}

uint32_t Render_HashLiveEfbCopy(uint32_t destAddr)
{
    auto it = s_efbCopiesLive.find(EfbCopyKey(destAddr));
    if (it == s_efbCopiesLive.end() || !it->second.tex) return 0;
    Flush();
    return HashTextureContents(it->second.tex, true);
}

uint32_t Render_HashScratchEfbCopy(uint32_t destAddr)
{
    auto it = s_efbCopiesScratch.find(EfbCopyKey(destAddr));
    if (it == s_efbCopiesScratch.end() || !it->second.tex) return 0;
    Flush();
    return HashTextureContents(it->second.tex, true);
}

uint32_t Render_ScratchEndDepthHash()
{
    Flush();
    return HashTextureContents(s_scratchDepth, true);
}

uint32_t Render_HashScratchColor()
{
    Flush();
    return HashTextureContents(s_scratchColor, true);
}

uint32_t Render_HashScratchDepth()
{
    Flush();
    return HashTextureContents(s_scratchDepth, true);
}

uint32_t Render_ScratchEndHash()
{
    Flush();
    uint32_t h = HashTextureContents(s_scratchColor, true);
    s_replayIsolation = false;
    SetEFBTarget();
    return h;
}

uint32_t Render_HashLiveEfb()
{
    Flush();
    return HashTextureContents(s_efbColor, true);
}

uint32_t Render_HashLiveDepth()
{
    Flush();
    return HashTextureContents(s_efbDepth, true);
}

uint32_t Render_HashScratchBlack()
{
    if (!EnsureScratchTargets()) return 0;
    float clear[4] = { 0, 0, 0, 1 };
    g_ctx->ClearRenderTargetView(s_scratchRTV, clear);
    return HashTextureContents(s_scratchColor, true);
}

bool Render_CompareLiveVsScratch(RenderEfbCompare& out, bool compareDepth)
{
    out = RenderEfbCompare{};
    if (!s_efbColor || !s_scratchColor || !g_ctx) return false;
    Flush();
    UnbindOMTargets();
    D3D11_TEXTURE2D_DESC d{};
    s_efbColor->GetDesc(&d);
    out.width = d.Width;
    out.height = d.Height;
    out.liveColorHash = HashTextureContents(s_efbColor, true);
    out.scratchColorHash = HashTextureContents(s_scratchColor, true);
    out.liveDepthHash = HashTextureContents(s_efbDepth, true);
    out.scratchDepthHash = HashTextureContents(s_scratchDepth, true);

    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    ID3D11Texture2D *stLive = nullptr, *stScr = nullptr;
    if (FAILED(g_device->CreateTexture2D(&sd, nullptr, &stLive))) return false;
    if (FAILED(g_device->CreateTexture2D(&sd, nullptr, &stScr)))
    {
        stLive->Release();
        return false;
    }
    g_ctx->CopyResource(stLive, s_efbColor);
    g_ctx->CopyResource(stScr, s_scratchColor);
    D3D11_MAPPED_SUBRESOURCE ml{}, ms{};
    if (FAILED(g_ctx->Map(stLive, 0, D3D11_MAP_READ, 0, &ml)) ||
        FAILED(g_ctx->Map(stScr, 0, D3D11_MAP_READ, 0, &ms)))
    {
        if (ml.pData) g_ctx->Unmap(stLive, 0);
        stLive->Release();
        stScr->Release();
        return false;
    }
    for (uint32_t y = 0; y < d.Height; y++)
    {
        const uint8_t* a = (const uint8_t*)ml.pData + (size_t)y * ml.RowPitch;
        const uint8_t* b = (const uint8_t*)ms.pData + (size_t)y * ms.RowPitch;
        for (uint32_t x = 0; x < d.Width; x++)
        {
            const uint8_t* pa = a + x * 4;
            const uint8_t* pb = b + x * 4;
            out.comparedPixels++;
            bool mism = false;
            uint32_t maxd = 0;
            uint32_t sumd = 0;
            for (int c = 0; c < 4; c++)
            {
                int diff = (int)pa[c] - (int)pb[c];
                if (diff < 0) diff = -diff;
                if (diff)
                {
                    mism = true;
                    if ((uint32_t)diff > maxd) maxd = (uint32_t)diff;
                    sumd += (uint32_t)diff;
                }
            }
            if (mism)
            {
                out.colorMismatch++;
                if (maxd > out.maxChannelDelta) out.maxChannelDelta = maxd;
                out.sumChannelDelta += sumd;
            }
        }
    }
    g_ctx->Unmap(stLive, 0);
    g_ctx->Unmap(stScr, 0);
    stLive->Release();
    stScr->Release();
    out.colorExact = (out.colorMismatch == 0);

    out.depthCompared = false;
    out.depthExact = false;
    if (compareDepth && s_efbDepth && s_scratchDepth)
    {
        // Serial staging readback (one attachment at a time). Dual concurrent
        // R32_TYPELESS staging maps have been observed to report false equality
        // on DXVK while content hashes diverge — hashes are authoritative.
        if (out.liveDepthHash != 0 && out.scratchDepthHash != 0 &&
            out.liveDepthHash == out.scratchDepthHash)
        {
            out.depthCompared = true;
            out.depthExact = true;
            out.depthMismatch = 0;
        }
        else if (out.liveDepthHash != out.scratchDepthHash)
        {
            out.depthCompared = true;
            out.depthExact = false;
            // Count mismatches via serial staging when possible.
            D3D11_TEXTURE2D_DESC dd{};
            s_efbDepth->GetDesc(&dd);
            D3D11_TEXTURE2D_DESC sdd = dd;
            sdd.Usage = D3D11_USAGE_STAGING;
            sdd.BindFlags = 0;
            sdd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            sdd.MiscFlags = 0;
            std::vector<uint32_t> livePix((size_t)dd.Width * dd.Height);
            ID3D11Texture2D* st = nullptr;
            bool counted = false;
            if (SUCCEEDED(g_device->CreateTexture2D(&sdd, nullptr, &st)))
            {
                D3D11_MAPPED_SUBRESOURCE m{};
                g_ctx->CopyResource(st, s_efbDepth);
                if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)))
                {
                    for (uint32_t y = 0; y < dd.Height; y++)
                    {
                        const uint32_t* row = (const uint32_t*)((const uint8_t*)m.pData + (size_t)y * m.RowPitch);
                        memcpy(livePix.data() + (size_t)y * dd.Width, row, (size_t)dd.Width * 4);
                    }
                    g_ctx->Unmap(st, 0);
                    g_ctx->CopyResource(st, s_scratchDepth);
                    if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)))
                    {
                        for (uint32_t y = 0; y < dd.Height; y++)
                        {
                            const uint32_t* row = (const uint32_t*)((const uint8_t*)m.pData + (size_t)y * m.RowPitch);
                            const uint32_t* liveRow = livePix.data() + (size_t)y * dd.Width;
                            for (uint32_t x = 0; x < dd.Width; x++)
                                if (liveRow[x] != row[x])
                                    out.depthMismatch++;
                        }
                        g_ctx->Unmap(st, 0);
                        counted = true;
                    }
                }
                st->Release();
            }
            if (!counted)
                out.depthMismatch = ~0u;
            else if (out.depthMismatch == 0)
                out.depthMismatch = 1;  // hash disagrees; never claim 0
        }
        else
            out.depthMismatch = ~0u;  // hashes unavailable
    }
    return true;
}

// Deferred everyPixel compare: staging copies + event query (no Map on begin).
struct AsyncCompareSlot
{
    ID3D11Texture2D* liveColor = nullptr;
    ID3D11Texture2D* scrColor = nullptr;
    ID3D11Query* query = nullptr;
    uint32_t width = 0, height = 0;
    uint32_t liveDepthHash = 0, scratchDepthHash = 0;
    bool compareDepth = false;
    bool occupied = false;
    bool failed = false;
};
static constexpr int kAsyncCmpSlots = 2;
static AsyncCompareSlot s_asyncCmp[kAsyncCmpSlots];
static uint32_t s_asyncCmpDepth = 0;

static void ReleaseAsyncSlot(AsyncCompareSlot& s)
{
    if (s.liveColor) { s.liveColor->Release(); s.liveColor = nullptr; }
    if (s.scrColor) { s.scrColor->Release(); s.scrColor = nullptr; }
    if (s.query) { s.query->Release(); s.query = nullptr; }
    s.occupied = false;
    s.failed = false;
}

int Render_CompareBeginAsync(bool compareDepth)
{
    if (!s_efbColor || !s_scratchColor || !g_ctx || !g_device) return -1;
    int slot = -1;
    for (int i = 0; i < kAsyncCmpSlots; i++)
        if (!s_asyncCmp[i].occupied) { slot = i; break; }
    if (slot < 0) return -1;

    Flush();
    UnbindOMTargets();
    AsyncCompareSlot& s = s_asyncCmp[slot];
    ReleaseAsyncSlot(s);
    D3D11_TEXTURE2D_DESC d{};
    s_efbColor->GetDesc(&d);
    s.width = d.Width;
    s.height = d.Height;
    s.compareDepth = compareDepth;
    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    if (FAILED(g_device->CreateTexture2D(&sd, nullptr, &s.liveColor)) ||
        FAILED(g_device->CreateTexture2D(&sd, nullptr, &s.scrColor)))
    {
        ReleaseAsyncSlot(s);
        return -1;
    }
    g_ctx->CopyResource(s.liveColor, s_efbColor);
    g_ctx->CopyResource(s.scrColor, s_scratchColor);
    // Capture depth fingerprints now — scratch may be reused before Poll.
    s.liveDepthHash = compareDepth ? HashTextureContents(s_efbDepth, true) : 0;
    s.scratchDepthHash = compareDepth ? HashTextureContents(s_scratchDepth, true) : 0;
    D3D11_QUERY_DESC qd{};
    qd.Query = D3D11_QUERY_EVENT;
    if (FAILED(g_device->CreateQuery(&qd, &s.query)))
    {
        ReleaseAsyncSlot(s);
        return -1;
    }
    g_ctx->End(s.query);
    s.occupied = true;
    s_asyncCmpDepth++;
    return slot;
}

bool Render_ComparePoll(int ticket, RenderEfbCompare& out, bool* stillPending)
{
    out = RenderEfbCompare{};
    if (stillPending) *stillPending = false;
    if (ticket < 0 || ticket >= kAsyncCmpSlots || !s_asyncCmp[ticket].occupied)
        return false;
    AsyncCompareSlot& s = s_asyncCmp[ticket];
    if (s.failed)
    {
        ReleaseAsyncSlot(s);
        if (s_asyncCmpDepth) s_asyncCmpDepth--;
        return false;
    }
    BOOL done = FALSE;
    const HRESULT hr = g_ctx->GetData(s.query, &done, sizeof(done), 0);
    if (hr == S_FALSE || !done)
    {
        if (stillPending) *stillPending = true;
        return false;
    }
    // Map staging and run the same everyPixel colour walk as the sync path.
    out.width = s.width;
    out.height = s.height;
    D3D11_MAPPED_SUBRESOURCE ml{}, ms{};
    if (FAILED(g_ctx->Map(s.liveColor, 0, D3D11_MAP_READ, 0, &ml)) ||
        FAILED(g_ctx->Map(s.scrColor, 0, D3D11_MAP_READ, 0, &ms)))
    {
        if (ml.pData) g_ctx->Unmap(s.liveColor, 0);
        ReleaseAsyncSlot(s);
        if (s_asyncCmpDepth) s_asyncCmpDepth--;
        return false;
    }
    uint32_t hLive = 2166136261u, hScr = 2166136261u;
    for (uint32_t y = 0; y < s.height; y++)
    {
        const uint8_t* a = (const uint8_t*)ml.pData + (size_t)y * ml.RowPitch;
        const uint8_t* b = (const uint8_t*)ms.pData + (size_t)y * ms.RowPitch;
        for (uint32_t x = 0; x < s.width; x++)
        {
            const uint8_t* pa = a + x * 4;
            const uint8_t* pb = b + x * 4;
            out.comparedPixels++;
            bool mism = false;
            uint32_t maxd = 0, sumd = 0;
            for (int c = 0; c < 4; c++)
            {
                int diff = (int)pa[c] - (int)pb[c];
                if (diff < 0) diff = -diff;
                hLive = (hLive ^ pa[c]) * 16777619u;
                hScr = (hScr ^ pb[c]) * 16777619u;
                if (diff)
                {
                    mism = true;
                    if ((uint32_t)diff > maxd) maxd = (uint32_t)diff;
                    sumd += (uint32_t)diff;
                }
            }
            if (mism)
            {
                out.colorMismatch++;
                if (maxd > out.maxChannelDelta) out.maxChannelDelta = maxd;
                out.sumChannelDelta += sumd;
            }
        }
    }
    g_ctx->Unmap(s.liveColor, 0);
    g_ctx->Unmap(s.scrColor, 0);
    out.liveColorHash = hLive ? hLive : 1u;
    out.scratchColorHash = hScr ? hScr : 1u;
    out.colorExact = (out.colorMismatch == 0);
    out.liveDepthHash = s.liveDepthHash;
    out.scratchDepthHash = s.scratchDepthHash;
    out.depthCompared = s.compareDepth && out.liveDepthHash != 0 && out.scratchDepthHash != 0;
    out.depthExact = out.depthCompared && (out.liveDepthHash == out.scratchDepthHash);
    out.depthMismatch = out.depthExact ? 0u : (out.depthCompared ? 1u : ~0u);
    ReleaseAsyncSlot(s);
    if (s_asyncCmpDepth) s_asyncCmpDepth--;
    return true;
}

void Render_CompareCancel(int ticket)
{
    if (ticket < 0 || ticket >= kAsyncCmpSlots) return;
    if (!s_asyncCmp[ticket].occupied) return;
    ReleaseAsyncSlot(s_asyncCmp[ticket]);
    if (s_asyncCmpDepth) s_asyncCmpDepth--;
}

uint32_t Render_CompareQueueDepth() { return s_asyncCmpDepth; }

// ------------------------------------------------------------------ flush
static uint32_t s_drawCalls = 0;
static std::atomic<uint64_t> s_flushTicks{ 0 };   // Platform_PerfCounter ticks; Perf_GxTimingOn only

uint64_t Render_TakeFlushNs()
{
    const uint64_t ticks = s_flushTicks.exchange(0, std::memory_order_relaxed);
    const uint64_t freq = Platform_PerfFrequency();
    return freq ? (uint64_t)((double)ticks * 1e9 / (double)freq) : 0;
}

void Render_Flush();

// A4c: shared GX batch → Vulkan (no D3D11 objects cross the boundary).
// A7n: GX decode writes into the A7c host pixel cache (no per-flush scratch mips).
static void ClearVertexAccum()
{
    s_verts.clear();
    s_indices.clear();
    if (s_vkPackedAccum || NativeRender_GeomPendingActive())
        NativeRender_GeomAbandonPending();
    s_vkPackedAccum = false;
}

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
    // A7i: SealGeom adopts pending packed verts; A7h packs HostVertex if needed.
    batch.xfmem = reinterpret_cast<const float*>(g_gx.xfmem);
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
    FillVSConstants(batch.vs, &flipX, &flipY);
    s_xfDirty = false;
    s_xfDirtyBegin = 0;
    s_xfDirtyEnd = 0;

    uint32_t zm = BP(0x40) & 0x1F;
    if (g_dbgNoDepth) zm &= ~1u;
    batch.depthTest = (zm & 1) != 0;
    batch.depthWrite = (zm & 0x10) != 0;
    batch.depthCompare = (uint8_t)((zm >> 1) & 7);
    const uint32_t bm = BP(0x41);
    batch.blendEnable = (bm & 1) != 0;
    batch.blendMode = (uint16_t)(bm & 0xFFFF);
    batch.pixelFormat = (uint8_t)PixelFormat();
    {
        // Match D3D11 GetBlendState write mask exactly.
        uint8_t mask = 0;
        if ((bm >> 3) & 1) mask |= 0x7; // RGB
        if (((bm >> 4) & 1) && batch.pixelFormat == 1) mask |= 0x8; // A only for RGBA6
        batch.colorWriteMask = mask;
    }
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
            }
        }
    }

    // A4e/A4f: full VSKey/PSKey IR + multi-texture (RAM mips + EFB-copy textures).
    BuildVSKey(batch.vsKey);
    BuildPSKey(batch.psKey);
    batch.hasShaderKeys = true;

    uint32_t usedMaps = 0;
    for (uint32_t st = 0; st < batch.psKey.numTevStages; st++)
    {
        uint32_t ord = (batch.psKey.tevOrder[st / 2] >> ((st & 1) * 12)) & 0xFFF;
        if ((ord >> 6) & 1) usedMaps |= 1u << (ord & 7);
    }
    for (uint32_t is = 0; is < batch.psKey.numIndStages; is++)
        usedMaps |= 1u << ((batch.psKey.indOrder >> (6 * is)) & 7);
    if (batch.psKey.numTexGens == 0) usedMaps = 0;
    batch.usedMaps = usedMaps;

    uint32_t texW[8] = { 1, 1, 1, 1, 1, 1, 1, 1 }, texH[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
    for (int m = 0; m < 8; m++)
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
                    if (metaRamSize != 0 && HostBytesMapped(PhysPtr(addr), metaRamSize))
                    {
                        look.ramSize = metaRamSize;
                        look.ramHash = HashBlock(PhysPtr(addr), metaRamSize);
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
        // TEX_MODE0 bits 5-7 hold the hardware encoding (the SDK converts its GX_*
        // enum): bits 5-6 mip mode (0 none, 1 point, 2 linear), bit 7 linear min.
        // Same decode as the D3D11 GetSampler.
        uint32_t minF = (mode0 >> 5) & 7;
        const uint32_t mipMode = minF & 3;
        if (mipMode != 0 && maxLod > 0)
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
        // Guest image address: skip the map rather than fault on unmapped memory.
        if (!HostBytesMapped(src, totalBytes)) continue;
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
        batch.tex[m].mipFilter = mipMode == 2 ? 1 : 0;
        batch.tex[m].minLod = 0.0f;
        batch.tex[m].maxLod = levels > 1 ? (float)(levels - 1) : 0.0f;
        batch.tex[m].key = key;
        batch.tex[m].contentHash = contentHash;
        batch.tex[m].use = true;
        batch.tex[m].wrapU = (uint8_t)(mode0 & 3);
        batch.tex[m].wrapV = (uint8_t)((mode0 >> 2) & 3);
        batch.tex[m].magLinear = (uint8_t)((mode0 >> 4) & 1);
        batch.tex[m].minLinear = (minF & 4) ? 1 : 0;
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
    const uint64_t tPrepEnd = freq ? Platform_PerfCounter() : 0;
    FillPSConstants(batch.ps, texW, texH);

    // Preserve A3x topology invalidation principle on the Vulkan path too.
    s_boundTopo = Topo::Invalid;

    std::string err;
    const uint64_t tSubmit0 = freq ? Platform_PerfCounter() : 0;
    // A7a: seal XF into host snapshot, then Vulkan records without reading g_gx.
    if (!NativeRender_SubmitDraw(batch, err))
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
                         g_gx.xfregs[XF_PROJECTION + 6], batch.vs.depth[3],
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


namespace
{
struct DlRange
{
    uint32_t start = 0;
    uint32_t count = 0;
    uint32_t vbase = 0;
    uint32_t comps = 0;
    uint8_t prim = 0;
};
struct DeadBuf
{
    ID3D11Buffer* b = nullptr;
    uint32_t frame = 0;
};
struct DlMesh
{
    uint64_t stamp = 0;
    ID3D11Buffer* vb = nullptr;
    ID3D11Buffer* ib = nullptr;
    std::vector<DlRange> draws;
    std::vector<HostVertex> bv;
    std::vector<uint32_t> bi;
    HostVertex spot{};
    bool haveSpot = false;
    uint32_t fpBases[24]{};
    uint64_t fpHead = 0;
    bool haveFp = false;
    // Previous GPU copy. Vertex streams often ping-pong between two stable
    // buffers; keeping one spare turns that into a hit instead of a rebuild.
    struct Alt
    {
        ID3D11Buffer* vb = nullptr;
        ID3D11Buffer* ib = nullptr;
        std::vector<DlRange> draws;
        uint32_t bases[24]{};
        uint64_t head = 0;
        bool live = false;
    } alt;
    VertexLayout spotLayout{};
    uint32_t spotOff = 0;
};

std::unordered_map<uint64_t, std::unique_ptr<DlMesh>> g_dlMeshes;
std::vector<DeadBuf> g_deadDl;
bool g_dlReserved = false;

void ReapDl()
{
    size_t w = 0;
    for (size_t i = 0; i < g_deadDl.size(); ++i)
    {
        if (g_framesPresented - g_deadDl[i].frame > 3)
            g_deadDl[i].b->Release();
        else
            g_deadDl[w++] = g_deadDl[i];
    }
    g_deadDl.resize(w);
}

void RetireDl(ID3D11Buffer* b)
{
    if (!b) return;
    g_deadDl.push_back(DeadBuf{ b, g_framesPresented });
}

bool MeshEnabled()
{
    static int s = -1;
    if (s < 0)
    {
        const char* e = std::getenv("SCR_DL_MESH");
        s = (e && e[0] == '0') ? 0 : 1;
    }
    return s != 0 && !VkGx_IsActive() && !GfxDiag::Off(GfxDiag::kDlMeshOff);
}
} // namespace

void* Render_DlMesh(uint32_t addr, uint32_t size)
{
    if (!MeshEnabled()) return nullptr;
    if (!g_dlReserved)
    {
        g_dlMeshes.reserve(65536);
        g_dlReserved = true;
    }
    const uint64_t key = ((uint64_t)addr << 32) | size;
    std::unique_ptr<DlMesh>& slot = g_dlMeshes[key];
    if (!slot) slot = std::make_unique<DlMesh>();
    return slot.get();
}

bool Render_DlReady(void* mesh, uint64_t stamp)
{
    if (!MeshEnabled() || A3u_PlayerOnlyMidActive() || A3a_DrawAttrEnabled()) return false;
    auto* m = static_cast<DlMesh*>(mesh);
    return m && m->vb && m->ib && m->haveSpot && m->stamp == stamp && !m->draws.empty();
}

bool Render_DlHasBuffers(void* mesh)
{
    auto* m = static_cast<DlMesh*>(mesh);
    return m && m->vb && m->ib && !m->draws.empty();
}

void Render_DlDrop(uint32_t addr, uint32_t size)
{
    const uint64_t key = ((uint64_t)addr << 32) | size;
    auto it = g_dlMeshes.find(key);
    if (it == g_dlMeshes.end()) return;
    if (!it->second)
    {
        g_dlMeshes.erase(it);
        return;
    }
    DlMesh& m = *it->second;
    if (s_ret.vb == m.vb || s_ret.ib == m.ib) s_ret = {};
    RetireDl(m.vb);
    RetireDl(m.ib);
    RetireDl(m.alt.vb);
    RetireDl(m.alt.ib);
    m.alt = {};
    m.vb = nullptr;
    m.ib = nullptr;
    m.haveSpot = false;
    m.haveFp = false;
    m.draws.clear();
    m.bv.clear();
    m.bi.clear();
    g_dlMeshes.erase(it);
}

bool Render_DlQuickHit(void* mesh, const uint32_t bases[24], uint64_t head)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m) return false;
    auto same = [&](uint64_t h, const uint32_t* b) {
        return h == head && std::memcmp(b, bases, sizeof(m->fpBases)) == 0;
    };
    if (m->haveFp && m->vb && m->ib && !m->draws.empty() && same(m->fpHead, m->fpBases))
        return true;
    if (!m->alt.live || !m->alt.vb || !m->alt.ib || m->alt.draws.empty() || !same(m->alt.head, m->alt.bases))
        return false;
    if ((s_ret.vb == m->vb || s_ret.ib == m->ib || s_ret.vb == m->alt.vb || s_ret.ib == m->alt.ib) && s_ret.count)
        Flush();
    if (s_ret.vb == m->vb || s_ret.ib == m->ib || s_ret.vb == m->alt.vb || s_ret.ib == m->alt.ib)
        s_ret = {};
    std::swap(m->vb, m->alt.vb);
    std::swap(m->ib, m->alt.ib);
    m->draws.swap(m->alt.draws);
    std::swap(m->fpHead, m->alt.head);
    uint32_t tmpBases[24];
    std::memcpy(tmpBases, m->fpBases, sizeof(tmpBases));
    std::memcpy(m->fpBases, m->alt.bases, sizeof(tmpBases));
    std::memcpy(m->alt.bases, tmpBases, sizeof(tmpBases));
    m->haveFp = true;
    m->alt.live = true;
    return true;
}

void Render_DlRemember(void* mesh, const uint32_t bases[24], uint64_t head, const VertexLayout& layout, uint32_t spotOff)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !m->vb) return;
    std::memcpy(m->fpBases, bases, sizeof(m->fpBases));
    m->fpHead = head;
    m->spotLayout = layout;
    m->spotOff = spotOff;
    m->haveFp = true;
}

bool Render_DlSpotStored(void* mesh, const uint8_t* dlBase)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !m->haveFp || !m->haveSpot || !dlBase) return false;
    return Render_DlSpotCheck(m, m->spotLayout, dlBase + m->spotOff);
}

bool Render_DlSpotCheck(void* mesh, const VertexLayout& layout, const uint8_t* data)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !m->haveSpot || !data) return false;
    HostVertex tmp;
    std::vector<uint8_t> skip;
    VertexLoader_Decode(layout, data, 1, &tmp, skip);
    return std::memcmp(tmp.pos, m->spot.pos, sizeof(tmp.pos)) == 0 && tmp.mtx[0] == m->spot.mtx[0];
}

void Render_DlBuildBegin(void* mesh)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m) return;
    if (m->haveFp && m->vb && m->ib && !m->draws.empty())
    {
        if ((s_ret.vb == m->vb || s_ret.ib == m->ib) && s_ret.count)
            Flush();
        if (s_ret.vb == m->vb || s_ret.ib == m->ib)
            s_ret = {};
        RetireDl(m->alt.vb);
        RetireDl(m->alt.ib);
        m->alt.vb = m->vb;
        m->alt.ib = m->ib;
        m->alt.draws.swap(m->draws);
        std::memcpy(m->alt.bases, m->fpBases, sizeof(m->alt.bases));
        m->alt.head = m->fpHead;
        m->alt.live = true;
        m->vb = nullptr;
        m->ib = nullptr;
    }
    m->bv.clear();
    m->bi.clear();
    m->draws.clear();
}

void Render_DlBuildAdd(void* mesh, const VertexLayout& layout, const uint8_t* data, uint32_t count, int prim)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !count || !data) return;
    DlRange rg;
    rg.vbase = (uint32_t)m->bv.size();
    rg.start = (uint32_t)m->bi.size();
    m->bv.resize(rg.vbase + count);
    std::vector<uint8_t> skip;
    VertexLoader_Decode(layout, data, count, m->bv.data() + rg.vbase, skip);
    const uint8_t* skipPtr = skip.empty() ? nullptr : skip.data();
    NativeDraw::Topology topo = NativeDraw::Topology::TriangleList;
    if (!NativeDraw::ExpandGxPrimitive(prim, rg.vbase, count, skipPtr, m->bi, topo))
        m->bv.resize(rg.vbase);
    rg.count = (uint32_t)m->bi.size() - rg.start;
    rg.prim = (uint8_t)prim;
    rg.comps = VertexLoader_Components(layout);
    m->draws.push_back(rg);
}

bool Render_DlBuildAndSubmit(void* mesh, const VertexLayout& layout, const uint8_t* data, uint32_t count, int prim,
                             uint32_t comps)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !count || !data || !s_ready) return false;
    if (A3u_PlayerOnlyMidActive() || A3a_DrawAttrEnabled()) return false;
    Render_DlBuildAdd(mesh, layout, data, count, prim);
    if (m->draws.empty()) return true;
    const DlRange& rg = m->draws.back();
    if (!rg.count || rg.vbase + count > m->bv.size()) return true;
    if (s_ret.count) Flush();
    const Topo topo = prim == 5 || prim == 6 ? Topo::Line : prim == 7 ? Topo::Point : Topo::Tri;
    if (!s_indices.empty() && (topo != s_topo || comps != s_batchComponents))
        Flush();
    s_topo = topo;
    s_batchComponents = comps;
    const uint32_t base = (uint32_t)s_verts.size();
    s_verts.resize(base + count);
    std::memcpy(s_verts.data() + base, m->bv.data() + rg.vbase, count * sizeof(HostVertex));
    const uint32_t* idx = m->bi.data() + rg.start;
    s_indices.reserve(s_indices.size() + rg.count);
    for (uint32_t i = 0; i < rg.count; i++)
        s_indices.push_back(base + (idx[i] - rg.vbase));
    if (s_verts.size() > 60000) Flush();
    return true;
}

void Render_DlCommit(void* mesh, uint64_t stamp)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !g_device) return;
    ReapDl();
    if ((s_ret.vb == m->vb || s_ret.ib == m->ib) && s_ret.count)
        Flush();
    if (s_ret.vb == m->vb || s_ret.ib == m->ib)
        s_ret = {};
    RetireDl(m->vb);
    RetireDl(m->ib);
    m->vb = nullptr;
    m->ib = nullptr;
    m->haveSpot = false;
    m->stamp = 0;
    if (m->bv.empty() || m->bi.empty() || m->draws.empty())
    {
        m->bv.clear();
        m->bi.clear();
        m->draws.clear();
        return;
    }
    m->spot = m->bv[m->draws[0].vbase < m->bv.size() ? m->draws[0].vbase : 0];
    m->haveSpot = true;
    D3D11_BUFFER_DESC vd{};
    vd.ByteWidth = (UINT)(m->bv.size() * sizeof(HostVertex));
    vd.Usage = D3D11_USAGE_IMMUTABLE;
    vd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA vsd{ m->bv.data(), 0, 0 };
    D3D11_BUFFER_DESC id{};
    id.ByteWidth = (UINT)(m->bi.size() * sizeof(uint32_t));
    id.Usage = D3D11_USAGE_IMMUTABLE;
    id.BindFlags = D3D11_BIND_INDEX_BUFFER;
    D3D11_SUBRESOURCE_DATA isd{ m->bi.data(), 0, 0 };
    if (FAILED(g_device->CreateBuffer(&vd, &vsd, &m->vb)) || FAILED(g_device->CreateBuffer(&id, &isd, &m->ib)))
    {
        RetireDl(m->vb);
        RetireDl(m->ib);
        m->vb = nullptr;
        m->ib = nullptr;
        m->haveSpot = false;
        m->draws.clear();
    }
    else
        m->stamp = stamp;
    m->bv.clear();
    m->bi.clear();
}

bool Render_DlDraw(void* mesh, uint32_t ordinal, int prim, uint32_t comps)
{
    auto* m = static_cast<DlMesh*>(mesh);
    if (!m || !m->vb || !m->ib || ordinal >= m->draws.size()) return false;
    const DlRange& rg = m->draws[ordinal];
    if (!rg.count) return true;
    prim = rg.prim;
    comps = rg.comps;
    const Topo topo = prim == 5 || prim == 6 ? Topo::Line : prim == 7 ? Topo::Point : Topo::Tri;
    if (!s_indices.empty()) Flush();
    const bool extend = s_ret.count && s_ret.vb == m->vb && s_ret.ib == m->ib &&
                        s_ret.start + s_ret.count == rg.start && s_topo == topo && s_batchComponents == comps;
    if (s_ret.count && !extend) Flush();
    if (!s_ret.count)
    {
        s_ret.vb = m->vb;
        s_ret.ib = m->ib;
        s_ret.start = rg.start;
        s_ret.count = 0;
        s_topo = topo;
        s_batchComponents = comps;
    }
    s_ret.count += rg.count;
    return true;
}

static void Flush()
{
    if ((s_indices.empty() && !s_ret.count) || !s_ready)
    {
        const uint32_t vc = s_vkPackedAccum ? NativeRender_GeomPendingVertCount() : (uint32_t)s_verts.size();
        GfxNative_NoteFlushBegin(s_flushFromIndexedXf, true, vc, (uint32_t)s_indices.size());
        s_ret = {};
        ClearVertexAccum();
        return;
    }
    const uint32_t vcBegin =
        s_vkPackedAccum ? NativeRender_GeomPendingVertCount() : (uint32_t)s_verts.size();
    GfxNative_NoteFlushBegin(s_flushFromIndexedXf, false, vcBegin, (uint32_t)s_indices.size());
    if (FlushVulkan())
        return;
    // Stage profile: Flush time not inside a nested stage-B region below is stage A.
    GxStageRegion gxStageFlush(kGxStageFlushA);
    // Status-line `flush`. Raw ticks, converted when the status line takes them.
    struct FlushClock
    {
        uint64_t t = Perf_GxTimingOn() ? Platform_PerfCounter() : 0;
        ~FlushClock()
        {
            if (t)
                s_flushTicks.fetch_add(Platform_PerfCounter() - t, std::memory_order_relaxed);
        }
    } flushClock;
    const bool a5kProf = GfxNative_ProfEnabled();
    const uint64_t tFlush0 = (FlushCpuProfOn() || a5kProf) ? Platform_PerfCounter() : 0;
    uint32_t cull = (BP(0x00) >> 14) & 3;
    if (cull == 3 && s_topo == Topo::Tri)
    {
        if (a5kProf) GfxNative_NoteFlushDetail(0, 0, 0, 0, 0, 0, false);
        s_verts.clear();
        s_indices.clear();
        s_ret = {};
        return;
    }

    VSKey vk;
    BuildVSKey(vk);
    PSKey pk;
    BuildPSKey(pk);
    ID3D11VertexShader* vs = GetVS(vk);
    ID3D11PixelShader* ps = GetPS(pk);
    if (!vs || !ps)
    {
        if (a5kProf) GfxNative_NoteFlushDetail(0, 0, 0, 0, 0, 0, false);
        s_verts.clear();
        s_indices.clear();
        s_ret = {};
        return;
    }
    uint64_t d3dSubmitNs = 0;

    // A3x diagnostic: SCR_A3T_BIND_CACHE=0 forces full rebind/refill every Flush
    // (isolates stale A3s/A3t host-state cache from other regressions).
    {
        static int disableCache = -1;
        if (disableCache < 0)
        {
            const char* e = std::getenv("SCR_A3T_BIND_CACHE");
            disableCache = (e && e[0] == '0') ? 1 : 0;
            if (disableCache)
                LOG_INFO("A3x: SCR_A3T_BIND_CACHE=0 — Flush bind/CB/tex/fill cache disabled");
        }
        if (disableCache || GfxDiag::Off(GfxDiag::kBindCacheOff))
            InvalidateHostBindCache();
    }

    // XF memory — A3x: always upload the full 0x680 SRV.
    // A3s partial UpdateSubresource(D3D11_BOX) produced stretched/corrupt geometry on
    // DXVK (byte-box updates to DEFAULT buffers are not reliably portable). Dirty
    // range tracking is retained for future aligned uploads / profiling only.
    if (s_xfDirty)
    {
        const uint64_t t0 = FlushCpuProfOn() ? Platform_PerfCounter() : 0;
        (void)s_xfDirtyBegin;
        (void)s_xfDirtyEnd;
        // The slow Aquarium stretch flushes with XF marked dirty several times
        // per frame even when the matrix block did not change. Upload a
        // seqlock snapshot: the guest thread writes these matrices while this
        // thread reads them, and a torn matrix is a triangle explosion.
        // Two banks: the snapshot becomes `uploaded` by a pointer swap rather than a
        // third 6.6 KB copy (heavy scenes upload this about 1,800 times a frame).
        static uint32_t bankA[NativeTransform::kDrawBankWords], bankB[NativeTransform::kDrawBankWords];
        static uint32_t* uploaded = bankA;
        uint32_t* const snap = uploaded == bankA ? bankB : bankA;
        static uint32_t uploadedSeq = 0xFFFFFFFFu;
        static bool have = false;
        const uint32_t seqNow = NativeTransform::WriteSeq();
        // Dirty is set more often than the matrices change. The same even
        // seqlock value means no write has landed since the last upload.
        if (have && seqNow == uploadedSeq)
        {
            s_xfDirty = false;
            s_xfDirtyBegin = 0;
            s_xfDirtyEnd = 0;
        }
        else
        {
        uint32_t seq = 0;
        bool settled = false;
        if (have && NativeTransform::DrawBankUnchanged(uploaded, &seq))
        {
            uploadedSeq = seq;
            settled = true;
        }
        else
        {
            seq = NativeTransform::CopyDrawBank(snap);
            // A writer that never left the odd seqlock state would hand us a
            // torn bank. Keep the previous upload and leave the dirty flag set.
            if (seq != 0xFFFFFFFFu)
            {
                settled = true;
                if (!have || std::memcmp(uploaded, snap, sizeof(bankA)) != 0)
                {
                    static_assert(sizeof(bankA) == 0x680 * 4, "XF SRV is 0x680 floats");
                    GxStageRegion gxStageXf(kGxStageXfUp);
                    D3D11_MAPPED_SUBRESOURCE xm;
                    if (SUCCEEDED(g_ctx->Map(s_xfBuf, 0, D3D11_MAP_WRITE_DISCARD, 0, &xm)))
                    {
                        std::memcpy(xm.pData, snap, sizeof(bankA));
                        g_ctx->Unmap(s_xfBuf, 0);
                        uploaded = snap;
                        have = true;
                        if (SubmitProfOn())
                        {
                            s_submit.updateSubN++;   // now a Map(WRITE_DISCARD), counted as before
                            s_submit.xfUploadN++;
                        }
                    }
                    else
                        settled = false;   // keep the dirty flag; retry on the next Flush
                }
            }
        }
        if (settled)
        {
            s_xfDirty = false;
            s_xfDirtyBegin = 0;
            s_xfDirtyEnd = 0;
            if (t0)
            {
                const uint64_t freq = Platform_PerfFrequency();
                if (freq)
                {
                    const uint64_t dt = (Platform_PerfCounter() - t0) * 1000000000ull / freq;
                    if (MidProfOn()) s_midXfUploadNs += dt;
                    if (FrameProfOn()) s_frameXfUploadNs += dt;
                    if (SubmitProfOn()) s_submit.updateSubNs += dt;
                }
            }
            if (seq != 0xFFFFFFFFu) uploadedSeq = seq;
        }
        }
    }

    // viewport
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
    D3D11_VIEWPORT vp{ vx * s_scale, vy * s_scale, vw * s_scale, vh * s_scale, 0.0f, 1.0f };
    {
        static int logged = 0;
        if (logged < 6)
        {
            logged++;
            const uint32_t* pp = &g_gx.xfregs[XF_PROJECTION];
            LOG_DEBUG("GX vp: wd={} ht={} xo={} yo={} so={:x} -> ({},{},{},{}) proj type={} p={} {} {} {} {} {}", wd, ht, xOrig, yOrig, so, vx, vy, vw, vh, pp[6],
                     AsFloat(pp[0]), AsFloat(pp[1]), AsFloat(pp[2]), AsFloat(pp[3]), AsFloat(pp[4]), AsFloat(pp[5]));
        }
    }
    if (vp.TopLeftX != s_boundVp[0] || vp.TopLeftY != s_boundVp[1] || vp.Width != s_boundVp[2] ||
        vp.Height != s_boundVp[3])
    {
        g_ctx->RSSetViewports(1, &vp);
        s_boundVp[0] = vp.TopLeftX;
        s_boundVp[1] = vp.TopLeftY;
        s_boundVp[2] = vp.Width;
        s_boundVp[3] = vp.Height;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;

    // scissor
    uint32_t tl = BP(0x20), br = BP(0x21);
    int sx0 = (int)((tl >> 12) & 0x7FF) - (int)xoff, sy0 = (int)(tl & 0x7FF) - (int)yoff;
    int sx1 = (int)((br >> 12) & 0x7FF) - (int)xoff + 1, sy1 = (int)(br & 0x7FF) - (int)yoff + 1;
    D3D11_RECT sr{ std::max(0, sx0) * s_scale, std::max(0, sy0) * s_scale, std::min(EFB_W, sx1) * s_scale, std::min(EFB_H, sy1) * s_scale };
    if (sr.right < sr.left) sr.right = sr.left;
    if (sr.bottom < sr.top) sr.bottom = sr.top;
    if (sr.left != s_boundScissor[0] || sr.top != s_boundScissor[1] || sr.right != s_boundScissor[2] ||
        sr.bottom != s_boundScissor[3])
    {
        g_ctx->RSSetScissorRects(1, &sr);
        s_boundScissor[0] = (int)sr.left;
        s_boundScissor[1] = (int)sr.top;
        s_boundScissor[2] = (int)sr.right;
        s_boundScissor[3] = (int)sr.bottom;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;

    const uint64_t tPrep0 = FlushCpuProfOn() ? Platform_PerfCounter() : 0;
    // A3t: skip FillVS when projection/viewport/materials/flip fingerprint matches.
    {
        uint64_t vsFp = Hash64(&g_gx.xfregs[XF_PROJECTION], 7 * sizeof(uint32_t));
        vsFp = Hash64(&g_gx.xfregs[XF_AMBIENT0], 4 * sizeof(uint32_t), vsFp);
        float vpz[2] = { XFFloat(0x1000 + XF_VIEWPORT + 2), XFFloat(0x1000 + XF_VIEWPORT + 5) };
        vsFp = Hash64(vpz, sizeof(vpz), vsFp);
        float fl[2] = { flipX, flipY };
        vsFp = Hash64(fl, sizeof(fl), vsFp);
        if (!(s_haveVsFillFp && vsFp == s_vsFillFp && s_haveVsCb))
        {
            VSConstants vc;
            FillVSConstants(vc, &flipX, &flipY);
            UpdateCBIfChanged(s_vsCB, vc, s_lastVsCb, s_haveVsCb);
            s_vsFillFp = vsFp;
            s_haveVsFillFp = true;
        }
        else if (SubmitProfOn()) s_submit.bindSkipped++;
    }

    // textures — A3t: reuse prior SRV/sampler/dims when map regs unchanged.
    uint32_t texW[8] = { 1, 1, 1, 1, 1, 1, 1, 1 }, texH[8] = { 1, 1, 1, 1, 1, 1, 1, 1 };
    ID3D11ShaderResourceView* srvs[8];
    ID3D11SamplerState* samps[8];
    for (int i = 0; i < 8; i++) { srvs[i] = s_dummySRV; samps[i] = s_pointClamp; }
    uint32_t usedMaps = 0;
    for (uint32_t st = 0; st < pk.numTevStages; st++)
    {
        uint32_t ord = (pk.tevOrder[st / 2] >> ((st & 1) * 12)) & 0xFFF;
        if ((ord >> 6) & 1) usedMaps |= 1 << (ord & 7);
    }
    for (uint32_t is = 0; is < pk.numIndStages; is++)
        usedMaps |= 1 << ((pk.indOrder >> (6 * is)) & 7);
    if (pk.numTexGens == 0) usedMaps = 0;
    uint32_t fp[8]{};
    bool texRegsSame = s_texFpValid && usedMaps == s_boundUsedMaps;
    for (int m = 0; m < 8; m++)
    {
        if (!(usedMaps & (1 << m))) continue;
        // Identity: image + mode + tlut regs (not guest EA alone).
        fp[m] = TexReg(m, 0x88, 0xA8) ^ (TexReg(m, 0x94, 0xB4) * 0x9E3779B9u) ^
                (TexReg(m, 0x80, 0xA0) * 0x85EBCA6Bu) ^ (TexReg(m, 0x84, 0xA4) * 0xC2B2AE35u) ^
                (TexReg(m, 0x98, 0xB8) * 0x27D4EB2Du);
        if (fp[m] != s_texFp[m]) texRegsSame = false;
    }
    if (texRegsSame)
    {
        for (int m = 0; m < 8; m++)
        {
            if (!(usedMaps & (1 << m))) continue;
            srvs[m] = s_boundSrvs[m] ? s_boundSrvs[m] : s_dummySRV;
            samps[m] = s_boundSamps[m] ? s_boundSamps[m] : s_pointClamp;
            texW[m] = s_texDimW[m] ? s_texDimW[m] : 1;
            texH[m] = s_texDimH[m] ? s_texDimH[m] : 1;
        }
        if (SubmitProfOn()) s_submit.bindSkipped += (uint64_t)__builtin_popcount(usedMaps);
    }
    else
    {
        for (int m = 0; m < 8; m++)
        {
            if (!(usedMaps & (1 << m))) continue;
            bool mips = false, efb = false;
            srvs[m] = GetTexture(m, &texW[m], &texH[m], &mips, &efb);
            if (!srvs[m]) srvs[m] = s_dummySRV;
            uint32_t mode0 = TexReg(m, 0x80, 0xA0);
            // The pyramid is native-sized and then magnified across the scaled EFB.
            // A point mag filter turns each bloom texel into a hard square.
            if (efb && BloomPyramidSize(texW[m], texH[m])) mode0 |= 1u << 4;
            samps[m] = GetSampler(mode0, TexReg(m, 0x84, 0xA4), mips);
            s_texFp[m] = fp[m];
            s_texDimW[m] = texW[m];
            s_texDimH[m] = texH[m];
            if (SubmitProfOn()) s_submit.texLookupN++;
        }
        s_texFpValid = true;
    }

    {
        const uint32_t* bp = NativeBP::RegMem();
        uint64_t psFp = Hash64(bp + 0x06, (0x0F - 0x06 + 1) * sizeof(uint32_t));
        psFp = Hash64(bp + 0x25, 2 * sizeof(uint32_t), psFp);
        psFp = Hash64(bp + 0x42, sizeof(uint32_t), psFp);
        psFp = Hash64(bp + 0xE0, (0xF5 - 0xE0 + 1) * sizeof(uint32_t), psFp);
        psFp = Hash64(g_tevKonst, sizeof(g_tevKonst), psFp);
        psFp = Hash64(texW, 8 * sizeof(uint32_t), psFp);
        psFp = Hash64(texH, 8 * sizeof(uint32_t), psFp);
        // FillPSConstants reads the viewport width (fog range) and the z range and
        // far z (depthParams: fog depth and per-pixel depth). A z-only viewport
        // change must refill, or those draws keep the previous viewport's depth.
        const float vpParams[3] = { XFFloat(0x1000 + XF_VIEWPORT), XFFloat(0x1000 + XF_VIEWPORT + 2),
                                    XFFloat(0x1000 + XF_VIEWPORT + 5) };
        psFp = Hash64(vpParams, sizeof(vpParams), psFp);
        psFp = Hash64(&s_scale, sizeof(s_scale), psFp);
        if (!(s_havePsFillFp && psFp == s_psFillFp && s_havePsCb))
        {
            PSConstants pc;
            FillPSConstants(pc, texW, texH);
            UpdateCBIfChanged(s_psCB, pc, s_lastPsCb, s_havePsCb);
            s_psFillFp = psFp;
            s_havePsFillFp = true;
        }
        else if (SubmitProfOn()) s_submit.bindSkipped++;
    }
    if (FlushCpuProfOn() && tPrep0)
    {
        const uint64_t freq = Platform_PerfFrequency();
        if (freq)
        {
            const uint64_t dt = (Platform_PerfCounter() - tPrep0) * 1000000000ull / freq;
            if (MidProfOn()) s_midFlushPrepNs += dt;
            if (FrameProfOn()) s_frameFlushPrepNs += dt;
        }
    }
    const bool texBindChanged = (usedMaps != s_boundUsedMaps) ||
                                std::memcmp(srvs, s_boundSrvs, sizeof(srvs)) != 0 ||
                                std::memcmp(samps, s_boundSamps, sizeof(samps)) != 0;
    if (CaptureDraws())
        CaptureLog(std::format("  psconst fogF=({},{},{},{}) fogI=({},{},{},{}) depth=({},{}) range0=({},{},{},{})",
                               s_lastPsCb.fogF[0], s_lastPsCb.fogF[1], s_lastPsCb.fogF[2], s_lastPsCb.fogF[3],
                               s_lastPsCb.fogI[0], s_lastPsCb.fogI[1], s_lastPsCb.fogI[2], s_lastPsCb.fogI[3],
                               s_lastPsCb.depthParams[0], s_lastPsCb.depthParams[1], s_lastPsCb.fogRange[0][0],
                               s_lastPsCb.fogRange[0][1], s_lastPsCb.fogRange[0][2], s_lastPsCb.fogRange[0][3]));

    // geometry — from here to the end of Flush is immediate-context work (stage B)
    GxStageRegion gxStageGeom(kGxStageGeomDraw);
    ID3D11Buffer* drawVb = s_vb;
    ID3D11Buffer* drawIb = s_ib;
    UINT stride = sizeof(HostVertex);
    UINT vbOff = 0;
    UINT ibOff = 0;
    UINT drawCount = (UINT)s_indices.size();
    UINT drawStart = 0;
    const bool retainedOnly = s_ret.count && s_indices.empty() && s_ret.vb && s_ret.ib;
    uint32_t vbytes = retainedOnly ? 0 : (uint32_t)(s_verts.size() * sizeof(HostVertex));
    uint32_t ibytes = retainedOnly ? 0 : (uint32_t)(s_indices.size() * 4);
    if (retainedOnly)
    {
        drawVb = s_ret.vb;
        drawIb = s_ret.ib;
        drawCount = s_ret.count;
        drawStart = s_ret.start;
    }
    else
    {
    EnsureBuffers(vbytes * 4, ibytes * 4);
    // Ring buffers: append with NO_OVERWRITE, discard only when wrapping, so the
    // driver does not have to rename a multi-megabyte buffer on every draw.
    D3D11_MAPPED_SUBRESOURCE m;
    UINT vbOffset = (s_vbPos + sizeof(HostVertex) - 1) / sizeof(HostVertex) * sizeof(HostVertex);
    bool vbWrap = vbOffset + vbytes > s_vbCap;
    if (vbWrap) vbOffset = 0;
    {
        const uint64_t tMap = SubmitProfOn() ? Platform_PerfCounter() : 0;
        g_ctx->Map(s_vb, 0, vbWrap ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m);
        memcpy((uint8_t*)m.pData + vbOffset, s_verts.data(), vbytes);
        g_ctx->Unmap(s_vb, 0);
        if (SubmitProfOn())
        {
            s_submit.mapN++;
            s_submit.unmapN++;
            if (tMap)
            {
                const uint64_t freq = Platform_PerfFrequency();
                if (freq) s_submit.mapNs += (Platform_PerfCounter() - tMap) * 1000000000ull / freq;
            }
        }
    }
    s_vbPos = vbOffset + vbytes;
    UINT ibOffset = s_ibPos;
    bool ibWrap = ibOffset + ibytes > s_ibCap;
    if (ibWrap) ibOffset = 0;
    {
        const uint64_t tMap = SubmitProfOn() ? Platform_PerfCounter() : 0;
        g_ctx->Map(s_ib, 0, ibWrap ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &m);
        memcpy((uint8_t*)m.pData + ibOffset, s_indices.data(), ibytes);
        g_ctx->Unmap(s_ib, 0);
        if (SubmitProfOn())
        {
            s_submit.mapN++;
            s_submit.unmapN++;
            if (tMap)
            {
                const uint64_t freq = Platform_PerfFrequency();
                if (freq) s_submit.mapNs += (Platform_PerfCounter() - tMap) * 1000000000ull / freq;
            }
        }
    }
    s_ibPos = ibOffset + ibytes;
    drawVb = s_vb;
    drawIb = s_ib;
    vbOff = vbOffset;
    ibOff = ibOffset;
    drawCount = (UINT)s_indices.size();
    }

    // Ring offsets become the draw's base vertex and start index (vbOff is a multiple
    // of the stride), so the buffers are bound only when they change.
    const INT baseVertex = (INT)(vbOff / stride);
    drawStart += ibOff / 4;
    if (s_layout != s_boundLayout)
    {
        g_ctx->IASetInputLayout(s_layout);
        s_boundLayout = s_layout;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (drawVb != s_boundVb)
    {
        const UINT zero = 0;
        g_ctx->IASetVertexBuffers(0, 1, &drawVb, &stride, &zero);
        s_boundVb = drawVb;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (drawIb != s_boundIb)
    {
        g_ctx->IASetIndexBuffer(drawIb, DXGI_FORMAT_R32_UINT, 0);
        s_boundIb = drawIb;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (s_topo != s_boundTopo)
    {
        g_ctx->IASetPrimitiveTopology(s_topo == Topo::Tri ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST
                                      : s_topo == Topo::Line ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST
                                                            : D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
        s_boundTopo = s_topo;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (vs != s_boundVS)
    {
        g_ctx->VSSetShader(vs, nullptr, 0);
        s_boundVS = vs;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (!s_boundVsCb)
    {
        g_ctx->VSSetConstantBuffers(0, 1, &s_vsCB);
        s_boundVsCb = true;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (!s_boundXfSrv)
    {
        g_ctx->VSSetShaderResources(0, 1, &s_xfSRV);
        s_boundXfSrv = true;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (ps != s_boundPS)
    {
        g_ctx->PSSetShader(ps, nullptr, 0);
        s_boundPS = ps;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (!s_boundPsCb)
    {
        g_ctx->PSSetConstantBuffers(0, 1, &s_psCB);
        s_boundPsCb = true;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    if (texBindChanged)
    {
        g_ctx->PSSetShaderResources(0, 8, srvs);
        g_ctx->PSSetSamplers(0, 8, samps);
        s_boundUsedMaps = usedMaps;
        std::memcpy(s_boundSrvs, srvs, sizeof(srvs));
        std::memcpy(s_boundSamps, samps, sizeof(samps));
        if (SubmitProfOn()) s_submit.bindCalls += 2;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped += 2;
    const uint32_t cullKey = (s_topo == Topo::Tri && !g_dbgNoCull) ? cull : 0;
    if (cullKey != s_boundCull)
    {
        g_ctx->RSSetState(GetRasterState(cullKey));
        s_boundCull = cullKey;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    ID3D11BlendState* blend = GetBlendState();
    if (blend != s_boundBlend)
    {
        g_ctx->OMSetBlendState(blend, nullptr, 0xFFFFFFFF);
        s_boundBlend = blend;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    ID3D11DepthStencilState* depth = GetDepthState();
    if (depth != s_boundDepth)
    {
        g_ctx->OMSetDepthStencilState(depth, 0);
        s_boundDepth = depth;
        if (SubmitProfOn()) s_submit.bindCalls++;
    }
    else if (SubmitProfOn()) s_submit.bindSkipped++;
    SetEFBTarget();
    if (CaptureDraws())
    {
        std::string t;
        for (int m = 0; m < 8; m++)
            if (usedMaps & (1 << m))
            {
                uint32_t img0 = TexReg(m, 0x88, 0xA8), img3 = TexReg(m, 0x94, 0xB4);
                // srv: low bits of the bound view (same texture object across draws and
                // frames); efb: 1 = the bound view is the EFB copy at that address,
                // 0 = an EFB copy exists there but RAM was bound, - = no EFB copy.
                const uint32_t ea = (img3 & 0xFFFFFF) << 5;
                auto ec = EfbCopyMap().find(EfbCopyKey(ea));
                const char* efbTag = ec == EfbCopyMap().end() ? "-" : (ec->second.srv == srvs[m] ? "1" : "0");
                t += std::format(" t{}={:08x}:{}x{}f{}:srv{:05x}:efb{}", m, ea, (img0 & 0x3FF) + 1, ((img0 >> 10) & 0x3FF) + 1,
                                 (img0 >> 20) & 15, (uint32_t)((uintptr_t)srvs[m] & 0xFFFFF), efbTag);
            }
        {
            uint32_t matA = g_gx.xfregs[XF_MATINDEX_A];
            uint32_t ti = (matA >> 6) & 63;
            t += std::format(" texgen0={:08x} post0={:08x} tm0idx={} row=", g_gx.xfregs[0x40], g_gx.xfregs[0x50], ti);
            for (int r = 0; r < 8; r++) t += std::format("{:.3f},", XFFloat(ti * 4 + r));
            t += " post=";
            uint32_t pb = 0x500 + (g_gx.xfregs[0x50] & 0x3F) * 4;
            for (int r = 0; r < 12; r++) t += std::format("{:.3f},", XFFloat(pb + r));
            t += std::format(" mode0={:06x} mode1={:06x} dual={}", TexReg(0, 0x80, 0xA0), TexReg(0, 0x84, 0xA4), g_gx.xfregs[0x12]);
        }
        {
            const uint32_t* pp = &g_gx.xfregs[XF_PROJECTION];
            t += std::format(" projv={:.4f},{:.4f},{:.4f},{:.4f},{:.6f},{:.6f} vpz={:.1f},{:.1f}", AsFloat(pp[0]), AsFloat(pp[1]), AsFloat(pp[2]), AsFloat(pp[3]), AsFloat(pp[4]), AsFloat(pp[5]),
                             XFFloat(0x1000 + XF_VIEWPORT + 2), XFFloat(0x1000 + XF_VIEWPORT + 5));
            if (!s_verts.empty())
            {
                uint32_t pidx = s_verts[0].mtx[0] & 0xFF;
                t += std::format(" pmtx{}=", pidx);
                for (int r = 0; r < 12; r++) t += std::format("{:.3f},", XFFloat(pidx * 4 + r));
            }
        }
        {
            static int dumped = 0;
            if (dumped++ == 1)
                if (FILE* f = fopen("capture_ps.hlsl", "w")) { fputs(GeneratePixelShader(pk).c_str(), f); fclose(f); }
        }
        t += std::format(" fogregs={:06x},{:06x},{:06x},{:06x},{:06x} range={:06x},{:06x},{:06x},{:06x},{:06x},{:06x}", BP(0xEE), BP(0xEF), BP(0xF0), BP(0xF1), BP(0xF2),
                         BP(0xE8), BP(0xE9), BP(0xEA), BP(0xEB), BP(0xEC), BP(0xED));
        t += std::format(" ksel={:06x},{:06x},{:06x},{:06x},{:06x},{:06x},{:06x},{:06x}", BP(0xF6), BP(0xF7), BP(0xF8), BP(0xF9), BP(0xFA), BP(0xFB), BP(0xFC), BP(0xFD));
        if (!s_verts.empty()) t += std::format(" v0col={:08x} v0uv=({:.3f},{:.3f}) v0pos=({:.1f},{:.1f},{:.1f})", s_verts[0].col[0], s_verts[0].tex[0][0], s_verts[0].tex[0][1],
                                               s_verts[0].pos[0], s_verts[0].pos[1], s_verts[0].pos[2]);
        CaptureLog(std::format("draw idx={}{} topo={} vc={:x} tev={} gens={} ind={} blend={:06x} z={:02x} cull={} fog={:x} af={:x} pf={} cc0={:06x} ac0={:06x} cc1={:06x} ac1={:06x} vp=({},{},{},{}) proj={} chan={:x}/{:x}{}",
            drawCount, retainedOnly ? std::format(" ret@{}", drawStart) : std::string(), (int)s_topo, s_batchComponents, pk.numTevStages, pk.numTexGens, pk.numIndStages, BP(0x41) & 0xFFFF, BP(0x40) & 0x1F, cull,
            pk.fogType, pk.alphaFunc, pk.pixelFormat, pk.colorComb[0], pk.alphaComb[0], pk.colorComb[1], pk.alphaComb[1], vx, vy, vw, vh,
            g_gx.xfregs[XF_PROJECTION + 6], vk.chan[0], vk.chan[2], t));
    }
    {
        const uint64_t tDix = (SubmitProfOn() || a5kProf) ? Platform_PerfCounter() : 0;
        g_ctx->DrawIndexed(drawCount, drawStart, baseVertex);
        GxStage_NoteDraw();
        if (tDix)
        {
            const uint64_t freq = Platform_PerfFrequency();
            if (freq)
            {
                const uint64_t dt = (Platform_PerfCounter() - tDix) * 1000000000ull / freq;
                d3dSubmitNs = dt;
                if (SubmitProfOn())
                {
                    s_submit.drawIndexedN++;
                    s_submit.drawIndexedNs += dt;
                }
            }
            else if (SubmitProfOn())
                s_submit.drawIndexedN++;
        }
        else if (SubmitProfOn())
            s_submit.drawIndexedN++;
    }
    s_drawCalls++;
    s_midDrawIndexed++;
    if (FrameProfOn()) s_frameDrawIndexed++;
    if (Capturing())
    {
        static int step = 0;
        if (step < 12)
        {
            char path[64];
            snprintf(path, sizeof(path), "efbstep_%02d.bmp", step++);
            SaveTextureBMP(s_efbColor, path);
        }
    }

    s_verts.clear();
    s_indices.clear();
    s_ret = {};
    if (tFlush0)
    {
        const uint64_t freq = Platform_PerfFrequency();
        if (freq)
        {
            const uint64_t dt = (Platform_PerfCounter() - tFlush0) * 1000000000ull / freq;
            if (a5kProf)
            {
                const uint64_t prepNs = dt > d3dSubmitNs ? dt - d3dSubmitNs : 0;
                // D3D GetTexture already fingerprints; texDecodeNs stays 0 (inside prep).
                GfxNative_NoteFlushDetail(dt, 0, prepNs, d3dSubmitNs, 0, 0, false);
            }
            if (FlushCpuProfOn())
            {
                if (MidProfOn())
                {
                    s_midFlushNs += dt;
                    s_midFlushCount++;
                }
                if (FrameProfOn())
                {
                    s_frameFlushNs += dt;
                    s_frameFlushCount++;
                }
                if (!MidProfOn() && !FrameProfOn())
                {
                    /* timed only for A5k */
                }
            }
        }
        else if (FlushCpuProfOn() && MidProfOn())
            s_midFlushCount++;
        else if (FlushCpuProfOn() && FrameProfOn())
            s_frameFlushCount++;
    }
}

// ------------------------------------------------------------------ GX callbacks
void Render_Draw(int prim, int vat, uint32_t count, const uint8_t* data, const VertexLayout& layout)
{
    GxStageRegion gxStageVtx(kGxStageVtx);   // vertex load + batching; nested Flush excluded
    if (!s_ready) return;
    ApplyPendingScaleDrop();
    if (s_ret.count) Flush();
    uint32_t comps = VertexLoader_Components(layout);
    Topo topo = prim == 5 || prim == 6 ? Topo::Line : prim == 7 ? Topo::Point : Topo::Tri;
    const bool vkPacked = VkGx_IsActive();
    if (!s_indices.empty() && (topo != s_topo || comps != s_batchComponents))
        Flush();
    s_topo = topo;
    s_batchComponents = comps;
    s_batchLayout = layout; // retained for diagnostics; host layout uses components

    // A3v: skip non-player draws BEFORE vertex decode during player-only mid.
    // Interleaved env draws (~23k) were dominating mid CPU via Decode.
    const uint8_t defRow = (uint8_t)(g_gx.xfregs[XF_MATINDEX_A] & 63);
    const bool direct = layout.posMtxIdx != 0;
    if (A3u_PlayerOnlyMidActive())
    {
        const uint8_t* rawMtx = (direct && count && layout.size) ? data : nullptr;
        const uint32_t rawStride = direct ? layout.size : 0;
        if (A3u_ShouldSkipDraw(direct, defRow, rawMtx, count, rawStride))
            return;
    }

    uint32_t base = 0;
    const uint8_t* decodedVerts = nullptr;
    uint32_t decodedStride = 0;
    const NativeVertex::Layout* packedLayout = nullptr;

    const uint64_t tDec0 = (MidProfOn() || FrameProfOn()) ? Platform_PerfCounter() : 0;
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
        if (!VertexLoader_DecodePacked(layout, data, count, *packedLayout, dst, s_skip))
        {
            NativeRender_GeomAbandonPending();
            s_vkPackedAccum = false;
            s_verts.clear();
            s_indices.clear();
            return;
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
        VertexLoader_Decode(layout, data, count, s_verts.data() + base, s_skip);
        decodedVerts = reinterpret_cast<const uint8_t*>(s_verts.data() + base);
        decodedStride = (uint32_t)sizeof(HostVertex);
    }
    if (tDec0)
    {
        const uint64_t freq = Platform_PerfFrequency();
        if (freq)
        {
            const uint64_t dt = (Platform_PerfCounter() - tDec0) * 1000000000ull / freq;
            if (MidProfOn())
            {
                s_midDrawDecodeNs += dt;
                s_midDrawCount++;
            }
            if (FrameProfOn()) s_frameDecodeNs += dt;
        }
        else if (MidProfOn())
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

static std::atomic<uint64_t> s_flushSrcXf{ 0 }, s_flushSrcBp{ 0 };
static std::atomic<uint32_t> s_flushBpReg[256];

void Render_NoteFlushSrc(int src, uint32_t bpReg)
{
    if (src == 1)
    {
        s_flushSrcBp.fetch_add(1, std::memory_order_relaxed);
        if (bpReg < 256u) s_flushBpReg[bpReg].fetch_add(1, std::memory_order_relaxed);
    }
    else
        s_flushSrcXf.fetch_add(1, std::memory_order_relaxed);
}

void Render_FlushSrcStats(uint64_t& xf, uint64_t& bp, uint32_t topReg[3], uint32_t topN[3], bool reset)
{
    xf = reset ? s_flushSrcXf.exchange(0, std::memory_order_relaxed)
               : s_flushSrcXf.load(std::memory_order_relaxed);
    bp = reset ? s_flushSrcBp.exchange(0, std::memory_order_relaxed)
               : s_flushSrcBp.load(std::memory_order_relaxed);
    uint32_t n[256];
    for (int i = 0; i < 256; i++)
        n[i] = reset ? s_flushBpReg[i].exchange(0, std::memory_order_relaxed)
                     : s_flushBpReg[i].load(std::memory_order_relaxed);
    for (int k = 0; k < 3; k++)
    {
        topReg[k] = 0;
        topN[k] = 0;
    }
    for (int i = 0; i < 256; i++)
    {
        if (n[i] <= topN[2]) continue;
        int slot = 2;
        if (n[i] > topN[0]) slot = 0;
        else if (n[i] > topN[1]) slot = 1;
        for (int j = 2; j > slot; j--)
        {
            topN[j] = topN[j - 1];
            topReg[j] = topReg[j - 1];
        }
        topN[slot] = n[i];
        topReg[slot] = (uint32_t)i;
    }
}

void Render_SetFlushOriginIndexedXf(bool fromIndexedXf) { s_flushFromIndexedXf = fromIndexedXf; }

bool Render_HasPendingDraw() { return !s_indices.empty() || s_ret.count != 0; }

void Render_OnXF(uint32_t addr, uint32_t count, bool indexed)
{
    if (addr < 0x1000) MarkXfDirtyRange(addr, count);
    // Netplay markers keep the last perspective projection (XF regs 0x1020..0x1026).
    if (addr <= 0x1026 && addr + count > 0x1020)
        Netplay_OnXfWrite(addr, count);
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
static void EFBPeek_FrameEnd();

void Render_OnBP(uint32_t reg, uint32_t oldValue, uint32_t newValue)
{
    if (reg == 0x52)
    {
        DoEFBCopy();
        return;
    }
    if (reg == 0x65)   // TLUT load
    {
        uint32_t ramAddr = (NativeBP::Reg(0x64) & 0xFFFFFF) << 5;
        uint32_t tmemAddr = (newValue & 0x3FF) << 9;
        uint32_t count = ((newValue >> 10) & 0x7FF) * 32;
        if (tmemAddr + count <= sizeof(s_tmem) && HostBytesMapped(PhysPtr(ramAddr), count))
            memcpy(s_tmem + tmemAddr, PhysPtr(ramAddr), count);
        return;
    }
    if (reg >= 0xE0 && reg <= 0xE7)
    {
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

static void DrawQuad(ID3D11PixelShader* ps, const UtilCB& cb, ID3D11BlendState* bs, ID3D11DepthStencilState* ds)
{
    // External path mutates IA/VS/PS/OM — drop Flush bind/CB cache so the next
    // GX Flush cannot skip stale topology/shader/RTV state.
    InvalidateHostBindCache();
    UpdateCB(s_utilCB, cb);
    g_ctx->IASetInputLayout(nullptr);
    g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    g_ctx->VSSetShader(s_quadVS, nullptr, 0);
    g_ctx->VSSetConstantBuffers(0, 1, &s_utilCB);
    g_ctx->PSSetShader(ps, nullptr, 0);
    g_ctx->PSSetConstantBuffers(0, 1, &s_utilCB);
    g_ctx->RSSetState(GetRasterState(0));
    g_ctx->OMSetBlendState(bs, nullptr, 0xFFFFFFFF);
    g_ctx->OMSetDepthStencilState(ds, 0);
    g_ctx->Draw(4, 0);
}

static ID3D11BlendState* s_clearBS[4];
static ID3D11DepthStencilState* s_clearDS[2];

// Blend/depth states shared by EFB clears and EFB copies.
static void EnsureClearStates()
{
    if (s_clearBS[0]) return;
    for (int i = 0; i < 4; i++)
    {
        D3D11_BLEND_DESC d{};
        d.RenderTarget[0].RenderTargetWriteMask = ((i & 1) ? (D3D11_COLOR_WRITE_ENABLE_RED | D3D11_COLOR_WRITE_ENABLE_GREEN | D3D11_COLOR_WRITE_ENABLE_BLUE) : 0) |
                                                  ((i & 2) ? D3D11_COLOR_WRITE_ENABLE_ALPHA : 0);
        g_device->CreateBlendState(&d, &s_clearBS[i]);
    }
    for (int i = 0; i < 2; i++)
    {
        D3D11_DEPTH_STENCIL_DESC d{};
        d.DepthEnable = i ? TRUE : FALSE;
        d.DepthWriteMask = i ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        d.DepthFunc = D3D11_COMPARISON_ALWAYS;
        g_device->CreateDepthStencilState(&d, &s_clearDS[i]);
    }
}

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
        std::string err;
        if (!NativeRender_Clear(clear, err))
            LOG_ERROR("vulkan gx clear failed: {}", err);
        s_boundTopo = Topo::Invalid;
        return;
    }
    bool colorUpd = (BP(0x41) >> 3) & 1;
    bool alphaUpd = ((BP(0x41) >> 4) & 1) && PixelFormat() == 1;
    bool zUpd = (BP(0x40) >> 4) & 1;
    EnsureClearStates();
    uint32_t ar = BP(0x4F), gb = BP(0x50);
    UtilCB cb{};
    cb.color[0] = (ar & 0xFF) / 255.0f;
    cb.color[3] = ((ar >> 8) & 0xFF) / 255.0f;
    cb.color[1] = ((gb >> 8) & 0xFF) / 255.0f;
    cb.color[2] = (gb & 0xFF) / 255.0f;
    if (PixelFormat() != 1) cb.color[3] = 1.0f;
    cb.params[0] = (float)(BP(0x51) & 0xFFFFFF) / 16777216.0f;
    cb.rect[0] = -1; cb.rect[1] = 1; cb.rect[2] = 1; cb.rect[3] = -1;
    D3D11_VIEWPORT vp{ 0, 0, (float)EFB_W * s_scale, (float)EFB_H * s_scale, 0, 1 };
    g_ctx->RSSetViewports(1, &vp);
    D3D11_RECT sr{ x0 * s_scale, y0 * s_scale, x1 * s_scale, y1 * s_scale };
    g_ctx->RSSetScissorRects(1, &sr);
    SetEFBTarget();
    int bsIdx = (colorUpd ? 1 : 0) | (alphaUpd ? 2 : 0);
    if (PixelFormat() != 1 && colorUpd) bsIdx |= 2;   // keep alpha at 1 in formats without alpha
    DrawQuad(s_clearPS, cb, s_clearBS[bsIdx], s_clearDS[zUpd ? 1 : 0]);
}

void Render_PresentXFB(ID3D11ShaderResourceView* srv, float u0, float v0, float u1, float v1);
static ID3D11Texture2D* s_xfbTex = nullptr;
static ID3D11RenderTargetView* s_xfbRTV = nullptr;
static ID3D11ShaderResourceView* s_xfbSRV = nullptr;

void Renderer_RepeatLastXfb()
{
    // Called on the guest thread (legacy uncapped pacing). The D3D11 immediate context
    // belongs to the GX thread, so present only while it is idle. A busy GX thread is
    // about to present a new frame anyway, so this repeat is skipped, not waited for.
    auto gpuLock = GX_TryLockGPU();
    if (!gpuLock.owns_lock() || !s_xfbSRV) return;
    Video_Present(s_xfbSRV, 0, 0, 1, 1);
    g_framesPresented++;
}

// A3o mid-frame unique present from scratch EFB (not a duplicate of s_xfbTex).
static ID3D11Texture2D* s_midXfbTex = nullptr;
static ID3D11ShaderResourceView* s_midXfbSRV = nullptr;
static std::atomic<uint64_t> s_uniqueMidPresentTotal{ 0 };

bool Render_PresentScratchUniqueMid(uint32_t* outColorHash)
{
    if (!g_device || !g_ctx || !s_scratchColor) return false;
    Flush();
    D3D11_TEXTURE2D_DESC sd{};
    s_scratchColor->GetDesc(&sd);
    D3D11_TEXTURE2D_DESC td{};
    if (s_midXfbTex) s_midXfbTex->GetDesc(&td);
    if (!s_midXfbTex || td.Width != sd.Width || td.Height != sd.Height)
    {
        if (s_midXfbSRV) { s_midXfbSRV->Release(); s_midXfbSRV = nullptr; }
        if (s_midXfbTex) { s_midXfbTex->Release(); s_midXfbTex = nullptr; }
        D3D11_TEXTURE2D_DESC d = sd;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        d.Usage = D3D11_USAGE_DEFAULT;
        d.CPUAccessFlags = 0;
        d.MiscFlags = 0;
        if (FAILED(g_device->CreateTexture2D(&d, nullptr, &s_midXfbTex)) || !s_midXfbTex)
            return false;
        if (FAILED(g_device->CreateShaderResourceView(s_midXfbTex, nullptr, &s_midXfbSRV)) ||
            !s_midXfbSRV)
        {
            s_midXfbTex->Release();
            s_midXfbTex = nullptr;
            return false;
        }
    }
    UnbindOMTargets();
    g_ctx->CopyResource(s_midXfbTex, s_scratchColor);
    // A3r: full every-pixel staging hash is multi-ms; only when SCR_MID_HASH=1 (diag).
    uint32_t h = 0;
    if (outColorHash)
    {
        static int s_midHash = -1;
        if (s_midHash < 0)
        {
            const char* e = std::getenv("SCR_MID_HASH");
            s_midHash = (e && e[0] && e[0] != '0') ? 1 : 0;
        }
        if (s_midHash)
            h = HashTextureContents(s_midXfbTex, true);
        *outColorHash = h;
    }
    Video_Present(s_midXfbSRV, 0, 0, 1, 1);
    g_framesPresented++;
    s_uniqueMidPresentTotal.fetch_add(1, std::memory_order_relaxed);
    // Re-bind scratch if isolation still requested.
    if (s_replayIsolation) SetEFBTarget();
    return true;
}

uint64_t Render_UniqueMidPresentTotal()
{
    return s_uniqueMidPresentTotal.load(std::memory_order_relaxed);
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

static void SaveTextureBMP(ID3D11Texture2D* tex, const char* path)
{
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(g_device->CreateTexture2D(&sd, nullptr, &st))) return;
    g_ctx->CopyResource(st, tex);
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)))
    {
        // Default: 2x downscale for smaller TAS dumps. A4k visual compare needs native
        // XFB resolution to match Vulkan EFB BMPs — set SCR_SHOTS_FULL=1.
        static int s_full = -1;
        if (s_full < 0)
        {
            const char* e = std::getenv("SCR_SHOTS_FULL");
            s_full = (e && e[0] && e[0] != '0') ? 1 : 0;
            if (s_full) LOG_INFO("A4k: SCR_SHOTS_FULL=1 — D3D --shots BMPs at native XFB size");
        }
        const uint32_t step = s_full ? 1u : 2u;
        uint32_t w = d.Width / step, h = d.Height / step;
        FILE* f = nullptr;
        if (!fopen_s(&f, path, "wb") && f)
        {
            uint32_t rowBytes = w * 3, pad = (4 - rowBytes % 4) % 4, img = (rowBytes + pad) * h;
            uint8_t hdr[54] = { 'B', 'M' };
            auto put32 = [&](int o, uint32_t v) { memcpy(hdr + o, &v, 4); };
            put32(2, 54 + img); put32(10, 54); put32(14, 40); put32(18, w); put32(22, h);
            hdr[26] = 1; hdr[28] = 24; put32(34, img);
            fwrite(hdr, 1, 54, f);
            std::vector<uint8_t> row(rowBytes + pad);
            for (int y = (int)h - 1; y >= 0; y--)
            {
                const uint8_t* src = (const uint8_t*)m.pData + (size_t)((uint32_t)y * step) * m.RowPitch;
                for (uint32_t x = 0; x < w; x++)
                {
                    const uint8_t* p = src + (size_t)x * step * 4;
                    row[x * 3 + 0] = p[2];
                    row[x * 3 + 1] = p[1];
                    row[x * 3 + 2] = p[0];
                }
                fwrite(row.data(), 1, row.size(), f);
            }
            fclose(f);
        }
        g_ctx->Unmap(st, 0);
    }
    st->Release();
}

// Full-resolution PNG for F12 user screenshots (BMP kept for TAS / --shots debug dumps).
static bool SaveTexturePNG(ID3D11Texture2D* tex, const std::filesystem::path& path)
{
    Image_Init();
    D3D11_TEXTURE2D_DESC d;
    tex->GetDesc(&d);
    D3D11_TEXTURE2D_DESC sd = d;
    sd.Usage = D3D11_USAGE_STAGING;
    sd.BindFlags = 0;
    sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    sd.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(g_device->CreateTexture2D(&sd, nullptr, &st))) return false;
    g_ctx->CopyResource(st, tex);
    bool ok = false;
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m)))
    {
        std::vector<uint32_t> rgba((size_t)d.Width * d.Height);
        for (uint32_t y = 0; y < d.Height; y++)
        {
            const auto* src = reinterpret_cast<const uint32_t*>((const uint8_t*)m.pData + (size_t)y * m.RowPitch);
            memcpy(rgba.data() + (size_t)y * d.Width, src, (size_t)d.Width * 4);
        }
        g_ctx->Unmap(st, 0);
        ok = Image_SavePNG(path, d.Width, d.Height, rgba.data());
    }
    st->Release();
    return ok;
}

// GX frame number at each texture eviction check (about once a second), to turn "unused
// for N seconds" into a frame number at any frame rate.
struct FrameAtMs { uint32_t frame; uint64_t ms; };
static std::deque<FrameAtMs> s_frameAt;
static uint64_t s_evictCheckMs = 0;

// The frame current N seconds ago (the newest check at least that old), 0 if the history
// does not reach back that far yet. A texture last used before it is older than N seconds.
static uint32_t FrameAtSecondsAgo(uint64_t nowMs, uint32_t seconds)
{
    uint32_t frame = 0;
    for (const FrameAtMs& f : s_frameAt)
    {
        if (nowMs - f.ms < (uint64_t)seconds * 1000) break;
        frame = f.frame;
    }
    return frame;
}

static void DoEFBCopy()
{
    // Stage B except nested Flushes (split A/B by their own regions) and Present.
    GxStageRegion gxStageEfb(kGxStageEfb);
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
        Flush();
        s_boundTopo = Topo::Invalid;
        if (toXFB)
        {
            if (s_replayIsolation) return;
            // A7e: XFB present is EFB→swapchain; seal rect at boundary (no guest VA to Vulkan).
            NativeXfbPresentRequest xfb{};
            xfb.sx = sx;
            xfb.sy = sy;
            xfb.sw = sw;
            xfb.sh = sh;
            std::string err;
            if (!NativeRender_PresentXfb(xfb, err))
                LOG_ERROR("vulkan gx present xfb failed: {}", err);
            else
            {
                g_framesPresented++;
                NoteStageForShots();
                extern void Perf_OnXfbCopy();
                Perf_OnXfbCopy();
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
                             "a7uInit={}/{} a7uGxCompat={}",
                             g_framesPresented, st.draws, st.vertices, st.indices, st.pipelineHits,
                             st.pipelineMisses, st.shaderCacheHits, st.shaderCacheMisses, st.spvCompileOk,
                             st.spvCompileFail, st.texUploads, st.texCacheHits, st.texCacheHashMiss,
                             st.texMipUploads, st.efbCopies,
                             st.efbCopyInline, st.efbCopySynced, st.efbCopySoftFlushes,
                             st.efbCopyFenceWaitNs / 1e6, st.xfUploads, st.xfDedupHits, st.xfBytesUploaded,
                             st.xfMemcpyNs / 1e6, st.descUpdates, st.descCacheHits, st.descCacheMisses,
                             st.presentWaitNs / 1e6, st.presentDrawFlushNs / 1e6, st.xfRingHighWater,
                             st.unsupportedOps, nr.drawsSubmitted, nr.xfSeals,
                             nr.xfSealBytes / (1024.0 * 1024.0), nr.xfAlreadySealed, nr.drawFails,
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
                             st.backendInits, st.backendInitFails, st.gxCompatDraws);
                }
            }
            if (clear) ClearEFB(sx, sy, sx + sw, sy + sh);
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
                static const uint32_t bppTable[16] = {4, 8, 8, 16, 16, 16, 32, 8,
                                                     8, 8, 8, 16, 16, 16, 16, 16};
                const uint32_t tw = half ? (uint32_t)std::max(1, sw / 2) : (uint32_t)sw;
                const uint32_t th = half ? (uint32_t)std::max(1, sh / 2) : (uint32_t)sh;
                req.ramSize = std::max<uint32_t>(32u, tw * th * bppTable[fmt & 15u] / 8u);
                // No fingerprint for a destination outside guest RAM (it would fault).
                if (HostBytesMapped(PhysPtr(destAddr), req.ramSize))
                {
                    req.ramHash = HashBlock(PhysPtr(destAddr), req.ramSize);
                    req.hasRamFingerprint = true;
                }
                else
                    req.ramSize = 0;
            }
            std::string copyErr;
            if (!NativeRender_CopyEfb(req, copyErr))
                LOG_ERROR("vulkan gx efb-copy-to-texture failed: {}", copyErr);
        }
        if (clear) ClearEFB(sx, sy, sx + sw, sy + sh);
        return;
    }

    // Snapshot EFB for sampling. Under scratch isolation, copy FROM scratch
    // attachments so EFB→tex feedback is reconstructed, not sampled from live.
    if (s_replayIsolation)
        Flush();
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    // A3x: DoEFBCopy + Video_Present blit stomp IA/VS/PS/OM. Without dropping the
    // A3t Flush bind cache, SetEFBTarget/ClearEFB/Flush skip rebinds (null RT,
    // blit CB, TRIANGLESTRIP topo, null input layout) → white/corrupt frames.
    InvalidateHostBindCache();
    // Full-EFB snapshots are only needed when this copy samples EFB (non-XFB).
    // Doing them here made every XFB present copy ~24 MiB at scale 3 (color+depth),
    // then copy the color region again below. Move them into the sampling branch.
    float u0 = (float)sx / EFB_W, v0 = (float)sy / EFB_H, u1 = (float)(sx + sw) / EFB_W, v1 = (float)(sy + sh) / EFB_H;

    if (CaptureDraws())
        CaptureLog(std::format("efbcopy ctl={:06x} src=({},{} {}x{}) dest={:08x} xfb={} clear={} pf={}", ctl, sx, sy, sw, sh, destAddr, toXFB, clear, PixelFormat()));
    if (toXFB)
    {
        // A2c: never present/count an XFB from experimental scratch replay.
        if (s_replayIsolation)
            return;

        // Black-screen RCA aid (stomp→spring HUD-only): rate-limited when an XFB
        // is presented with zero 3D draws since the previous XFB. Does not alter
        // rendering — diagnostics only. Enable with SCR_GX_XFB_DIAG=1.
        static uint32_t s_drawsAtLastXfb = 0;
        static uint32_t s_zeroDrawXfbWarns = 0;
        const uint32_t drawsSince = s_drawCalls - s_drawsAtLastXfb;
        if (drawsSince == 0 && getenv("SCR_GX_XFB_DIAG") && s_zeroDrawXfbWarns < 32)
        {
            LOG_WARN("gx: XFB present with 0 draws since last XFB (frame={} clear={} src={}x{}@{},{} dest={:08x})",
                     g_framesPresented, clear, sw, sh, sx, sy, destAddr);
            s_zeroDrawXfbWarns++;
        }
        s_drawsAtLastXfb = s_drawCalls;
        Perf_NoteXfbDraws(drawsSince);

        uint32_t w = sw * s_scale, h = sh * s_scale;
        D3D11_TEXTURE2D_DESC td{};
        if (s_xfbTex) s_xfbTex->GetDesc(&td);
        if (!s_xfbTex || td.Width != w || td.Height != h)
        {
            if (s_xfbSRV) s_xfbSRV->Release();
            if (s_xfbRTV) s_xfbRTV->Release();
            if (s_xfbTex) s_xfbTex->Release();
            D3D11_TEXTURE2D_DESC d{};
            d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
            d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            d.SampleDesc.Count = 1;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            g_device->CreateTexture2D(&d, nullptr, &s_xfbTex);
            g_device->CreateRenderTargetView(s_xfbTex, nullptr, &s_xfbRTV);
            g_device->CreateShaderResourceView(s_xfbTex, nullptr, &s_xfbSRV);
        }
        D3D11_BOX box{ (UINT)(sx * s_scale), (UINT)(sy * s_scale), 0, (UINT)((sx + sw) * s_scale), (UINT)((sy + sh) * s_scale), 1 };
        g_ctx->CopySubresourceRegion(s_xfbTex, 0, 0, 0, 0, s_efbColor, 0, &box);
        EFBPeek_FrameEnd();
        extern void Perf_OnXfbCopy();
        Perf_OnXfbCopy();
        GxStage_FrameEnd();
        Video_Present(s_xfbSRV, 0, 0, 1, 1);
        g_framesPresented++;
        if (GfxNative_ProfEnabled() && (g_framesPresented % 64u) == 1u)
            GfxNative_LogStats("d3d");
        NoteStageForShots();
        if (g_screenshotEvery && g_framesPresented >= g_screenshotStart && (g_framesPresented % g_screenshotEvery) == 0)
        {
            char path[64];
            snprintf(path, sizeof(path), "shot_%04u.bmp", g_framesPresented / g_screenshotEvery);
            SaveTextureBMP(s_xfbTex, path);
            WriteShotSidecar(path, "d3d11");
        }
        if (s_userScreenshot.exchange(false, std::memory_order_relaxed))
        {
            namespace fs = std::filesystem;
            fs::path dir = Platform_UserDir() / "screenshots";
            std::error_code ec;
            fs::create_directories(dir, ec);
            using clock = std::chrono::system_clock;
            auto t = clock::to_time_t(clock::now());
            std::tm tm{};
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            fs::path path = dir / std::format("scr_{:04d}{:02d}{:02d}_{:02d}{:02d}{:02d}.png", tm.tm_year + 1900,
                                             tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
            if (SaveTexturePNG(s_xfbTex, path))
            {
                LOG_INFO("screenshot saved to {}", path.string());
                Overlay_Toast(("Screenshot saved: " + path.filename().string()).c_str());
                if (g_config.screenshotKeep > 0)
                {
                    std::vector<fs::path> pngs;
                    for (const auto& e : fs::directory_iterator(dir, ec))
                    {
                        if (ec || !e.is_regular_file()) continue;
                        if (e.path().extension() != ".png") continue;
                        pngs.push_back(e.path());
                    }
                    std::sort(pngs.begin(), pngs.end(), [](const fs::path& a, const fs::path& b) {
                        return a.filename() > b.filename();
                    });
                    for (size_t i = (size_t)g_config.screenshotKeep; i < pngs.size(); i++)
                    {
                        fs::remove(pngs[i], ec);
                        ec.clear();
                    }
                }
            }
            else
            {
                LOG_ERROR("screenshot failed: {}", path.string());
                Overlay_Toast("Screenshot failed");
            }
        }
        Tas_OnPresent([](const char* path) { SaveTextureBMP(s_xfbTex, path); });
        A2gNat_OnPresent();
        s_frame++;
        if (Perf_GxTimingOn() && (s_frame % 1200) == 0)
        {
            LOG_INFO("tex-hash-skip: {} skips ({:.1f} MB) per 1200 frames; check {} / changed unflushed {}",
                     s_texSkipN, s_texSkipBytes / 1048576.0, s_texCheckN, s_texCheckMiss);
            s_texSkipN = s_texSkipBytes = s_texCheckN = 0;
        }
        // Evict stale GPU textures so long sessions do not unbounded-grow VRAM: those not
        // used for 10 s of wall time (HD replacements 20 s). The age is in seconds, not
        // frames: 600 frames was 10 s at 60 FPS but 2.5 s at 240, and the textures of an
        // area left for a moment were decoded again on the way back. Hard caps catch
        // thrashing/unique-addr storms.
        const uint64_t nowMs = Platform_TickMs();
        if (nowMs - s_evictCheckMs >= 1000)
        {
            // A gap with no pictures (paused while in the background, a long load) is not
            // time the textures went unused: start the history again.
            if (nowMs - s_evictCheckMs > 3000) s_frameAt.clear();
            s_evictCheckMs = nowMs;
            s_frameAt.push_back({ s_frame, nowMs });
            while (s_frameAt.size() > 64) s_frameAt.pop_front();
            const uint32_t cutoff10 = FrameAtSecondsAgo(nowMs, 10);
            HiRes_EvictBefore(FrameAtSecondsAgo(nowMs, 20));
            auto evictAged = [&](auto& cache, uint32_t cutoff) {
                if (!cutoff) return;
                for (auto it = cache.begin(); it != cache.end();)
                {
                    if (it->second.lastFrame < cutoff) { ReleaseTex(it->second); it = cache.erase(it); }
                    else ++it;
                }
            };
            auto evictCap = [&](auto& cache, size_t cap) {
                // One pass: find the lastFrame below which entries go, then drop them.
                // Removing the oldest one at a time rescanned the whole cache per entry,
                // which in a storm of unique textures (what the cap is for) cost a hitch.
                if (cache.size() <= cap) return;
                std::vector<uint32_t> frames;
                frames.reserve(cache.size());
                for (auto& kv : cache) frames.push_back(kv.second.lastFrame);
                size_t drop = cache.size() - cap;
                std::nth_element(frames.begin(), frames.begin() + (drop - 1), frames.end());
                const uint32_t limit = frames[drop - 1];   // drop entries at or below this
                for (auto it = cache.begin(); it != cache.end() && drop;)
                {
                    if (it->second.lastFrame <= limit)
                    {
                        ReleaseTex(it->second);
                        it = cache.erase(it);
                        drop--;
                    }
                    else
                        ++it;
                }
            };
            evictAged(s_texCache, cutoff10);
            evictAged(s_efbCopiesLive, cutoff10);
            evictCap(s_texCache, 4096);
            evictCap(s_efbCopiesLive, 256);
        }
        ApplyTexturePackToggle();
        HiRes_SetFrame(s_frame);
        if ((g_framesPresented % 300) == 0)
            LOG_INFO("GX: {} frames, {} shaders (vs {} / ps {}), {} textures, {} efbCopies, {} hires",
                     g_framesPresented, s_vsCache.size() + s_psCache.size(),
                     s_vsCache.size(), s_psCache.size(), s_texCache.size(),
                     s_efbCopiesLive.size(), HiRes_LoadedCount());
    }
    else
    {
        // A2g selftest: do not overwrite retained scratch EFB→tex gens; still honour
        // the EFB clear bit so subsequent producer draws match live ordering.
        if (s_replayIsolation && s_scratchSkipEfbTexCopy)
        {
            if (clear)
                ClearEFB(sx, sy, sx + sw, sy + sh);
            SetEFBTarget();
            return;
        }
        // copy to texture
        uint32_t fmt = ((ctl >> 4) & 7) * 2 + ((ctl >> 3) & 1) * 0;   // placeholder, replaced below
        uint32_t tp = (ctl >> 3) & 0xF;
        fmt = (tp >> 1) | ((tp & 1) << 3);
        bool intensity = (ctl >> 15) & 1;
        bool depthSrc = PixelFormat() == 3;
        uint32_t tw = half ? std::max(1, sw / 2) : sw;
        uint32_t th = half ? std::max(1, sh / 2) : sh;
        // Bloom pyramid copies (160x120 and its mips) are authored at native
        // size. Storing them at the internal scale keeps the bright silhouette.
        const bool bloom = !half && s_scale > 1 && BloomPyramidSize(tw, th);
        uint32_t rw = (half || bloom) ? tw : tw * (uint32_t)s_scale;
        uint32_t rh = (half || bloom) ? th : th * (uint32_t)s_scale;
        const int box = half ? std::max(1, s_scale) * 2 : (bloom ? std::max(1, s_scale) : 1);

        auto& efbMap = EfbCopyMap();
        const uint32_t efbKey = EfbCopyKey(destAddr);
        const bool replacedPrior = (efbMap.find(efbKey) != efbMap.end() && efbMap[efbKey].efbGenId != 0);
        TexEntry& e = efbMap[efbKey];
        if (!e.tex || e.w != rw || e.h != rh)
        {
            ReleaseTex(e);
            CreateTexture(e, rw, rh, 1, nullptr, true);
        }
        if (!e.rtv && e.tex)
            g_device->CreateRenderTargetView(e.tex, nullptr, &e.rtv);
        EnsureClearStates();
        // Binding only the copy target also unbinds the EFB RTV and DSV, so the
        // live EFB can be sampled below without an intermediate copy.
        g_ctx->OMSetRenderTargets(1, &e.rtv, nullptr);
        D3D11_VIEWPORT vp{ 0, 0, (float)rw, (float)rh, 0, 1 };
        g_ctx->RSSetViewports(1, &vp);
        D3D11_RECT sr{ 0, 0, (LONG)rw, (LONG)rh };
        g_ctx->RSSetScissorRects(1, &sr);
        UtilCB cb{};
        cb.rect[0] = -1; cb.rect[1] = 1; cb.rect[2] = 1; cb.rect[3] = -1;
        cb.uv[0] = u0; cb.uv[1] = v0; cb.uv[2] = u1; cb.uv[3] = v1;
        cb.color[0] = (float)box;
        cb.params[1] = (float)s_scale;
        cb.params[2] = 1.0f / EFB_W;
        cb.params[3] = 1.0f / EFB_H;
        cb.iparams[0] = fmt;
        cb.iparams[1] = intensity && fmt < 4 ? 1 : 0;
        cb.iparams[2] = depthSrc ? 1 : 0;
        cb.iparams[3] = half ? 1 : 0;
        // The copy shader reads either colour (t0) or depth (t1), never both. The live
        // EFB is sampled in place; it used to be duplicated whole (colour and depth,
        // at the internal scale) before every copy. The isolated replay path renders
        // into scratch targets that have no SRVs, so it still copies, and only the
        // surface the shader reads.
        ID3D11ShaderResourceView* srvs[2] = { nullptr, nullptr };
        const bool scratchSrc = s_replayIsolation && (s_scratchColor || s_scratchDepth);
        if (!scratchSrc)
        {
            if (depthSrc) srvs[1] = s_efbDepthSRV;
            else srvs[0] = s_efbSRV;
        }
        else if (EnsureEfbCopySources())
        {
            ID3D11Texture2D* srcColor = s_scratchColor ? s_scratchColor : s_efbColor;
            ID3D11Texture2D* srcDepth = s_scratchDepth ? s_scratchDepth : s_efbDepth;
            if (depthSrc)
            {
                g_ctx->CopyResource(s_efbDepthCopy, srcDepth);
                srvs[1] = s_efbDepthCopySRV;
            }
            else
            {
                g_ctx->CopyResource(s_efbColorCopy, srcColor);
                srvs[0] = s_efbColorCopySRV;
            }
        }
        g_ctx->PSSetShaderResources(0, 2, srvs);
        g_ctx->PSSetSamplers(0, 1, &s_linearClamp);
        DrawQuad(s_copyPS, cb, s_clearBS[3], s_clearDS[0]);
        ID3D11ShaderResourceView* nulls[2] = { nullptr, nullptr };
        g_ctx->PSSetShaderResources(0, 2, nulls);
        // remember the RAM content so later CPU-side uploads invalidate the copy
        static const uint32_t bppTable[16] = { 4, 8, 8, 16, 16, 16, 32, 8, 8, 8, 8, 16, 16, 16, 16, 16 };
        e.ramSize = std::max<uint32_t>(32, tw * th * bppTable[fmt & 15] / 8);
        // ramSize 0 (no RAM check, copy not kept past this frame) when the destination
        // is outside guest RAM: hashing it would fault.
        e.ramEpoch = 0;
        if (HostBytesMapped(PhysPtr(destAddr), e.ramSize))
        {
            e.ramEpoch = TexHashSkipMode() ? FlushTrack_Advance() : 0;
            e.ramHash = HashBlock(PhysPtr(destAddr), e.ramSize);
        }
        else
            e.ramSize = 0;
        e.hashedFrame = s_frame;
        e.efbCopy = true;
        e.lastFrame = s_frame;
        e.efbGenId = s_efbCopyGenCounter++;
        e.createFrame = s_frame;
        e.createXfb = g_framesPresented;
        e.createSim = Perf_GuestFrameIndex();
        if (!s_replayIsolation && A2gNat_Enabled())
            A2gNat_OnCreate(efbKey, e.efbGenId, s_frame, e.createXfb, e.createSim, rw, rh, fmt,
                            replacedPrior);
        if (A2c_ClosureCaptureEnabled() && !s_replayIsolation)
        {
            uint32_t cf = 0;
            if (half) cf |= A2bEfbCopy_Half;
            if (depthSrc) cf |= A2bEfbCopy_DepthSrc;
            if (intensity) cf |= A2bEfbCopy_Intensity;
            A2b_OnEfbCopy(efbKey, ctl, (uint32_t)sx, (uint32_t)sy, (uint32_t)sw, (uint32_t)sh,
                          fmt, cf, e.efbGenId, e.createFrame, e.createXfb);
        }
        if (CaptureDraws())
        {
            char path[64];
            snprintf(path, sizeof(path), "efb_%08x_f%u_%u.bmp", efbKey, fmt, g_framesPresented + 1);
            SaveTextureBMP(e.tex, path);
        }
        // also report actual texel dimensions (unscaled) through w/h used for texDim
        e.w = rw;
        e.h = rh;
    }

    if (clear)
        ClearEFB(sx, sy, sx + sw, sy + sh);
    // A2d: pass-entry EFB for the *next* archived frame is post-clear (or
    // post-XFB when clear bit is off). Capture here — not inside OnXfbCopy —
    // so the snapshot matches live pass starting conditions.
    if (toXFB && !s_replayIsolation)
        A2b_OnPassEntryEfb();
    SetEFBTarget();
}

// CPU EFB peeks (occlusion tests for flares and particles). Reading the EFB back on
// demand blocks the game thread until the GPU has finished the frame (several ms during
// effect-heavy scenes), which delayed interrupts and made the audio stutter. Instead,
// the end of each frame starts an asynchronous copy into staging textures; a frame
// later it is mapped without waiting and kept as a native-resolution snapshot. Peeks
// read the latest snapshot (one frame old) and never touch the GPU.
// The snapshot stays mapped until the next one replaces it and each peek converts just
// its own pixel: converting the whole 640x528 colour and depth every frame was about
// 16% of the GX thread's CPU in stg110, for a game that reads a handful of pixels.
static std::mutex s_peekMutex;
static std::atomic<int> s_peekIdleFrames{ 1000 };   // frames since the last peek
static ID3D11Texture2D* s_peekStage[2][2];          // [slot][0 color, 1 depth]
static bool s_peekPending[2];
static int s_peekSlot = 0;
struct PeekMap
{
    int slot = -1;   // staging slot held mapped, -1 none
    const uint8_t* color = nullptr;
    const uint8_t* depth = nullptr;
    uint32_t colorPitch = 0, depthPitch = 0;
    int scale = 1;
};
static PeekMap s_peekMap;   // under s_peekMutex

// GX thread. Must run before a held slot is written or released.
static void PeekUnmapHeld()
{
    std::lock_guard lk(s_peekMutex);
    if (s_peekMap.slot < 0) return;
    g_ctx->Unmap(s_peekStage[s_peekMap.slot][0], 0);
    g_ctx->Unmap(s_peekStage[s_peekMap.slot][1], 0);
    s_peekMap = PeekMap{};
}

static void ResizeEfb(int newScale)
{
    if (!g_device || newScale < 1 || newScale >= s_scale) return;
    auto rel = [](auto*& p) {
        if (p) { p->Release(); p = nullptr; }
    };
    rel(s_efbRTV); rel(s_efbSRV); rel(s_efbColor);
    rel(s_efbDSV); rel(s_efbDepthSRV); rel(s_efbDepth);
    rel(s_efbColorCopySRV); rel(s_efbColorCopy);
    rel(s_efbDepthCopySRV); rel(s_efbDepthCopy);
    rel(s_scratchRTV); rel(s_scratchColor);
    rel(s_scratchDSV); rel(s_scratchDepth);
    for (int i = 0; i < kA3uBgSlots; i++)
    {
        rel(s_a3uBgColor[i]);
        rel(s_a3uBgDepth[i]);
    }
    for (int i = 0; i < kEfbInSlots; i++)
    {
        rel(s_efbIn[i].color);
        rel(s_efbIn[i].depth);
        s_efbIn[i].valid = false;
        s_efbIn[i].w = s_efbIn[i].h = 0;
    }
    PeekUnmapHeld();
    for (int i = 0; i < 2; i++)
    {
        rel(s_peekStage[i][0]);
        rel(s_peekStage[i][1]);
        s_peekPending[i] = false;
    }
    const int prev = s_scale;
    s_scale = newScale;
    s_scaleLive.store(newScale, std::memory_order_relaxed);
    D3D11_TEXTURE2D_DESC td{};
    td.Width = EFB_W * s_scale;
    td.Height = EFB_H * s_scale;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    g_device->CreateTexture2D(&td, nullptr, &s_efbColor);
    g_device->CreateRenderTargetView(s_efbColor, nullptr, &s_efbRTV);
    g_device->CreateShaderResourceView(s_efbColor, nullptr, &s_efbSRV);
    td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    g_device->CreateTexture2D(&td, nullptr, &s_efbDepth);
    D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT;
    dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    g_device->CreateDepthStencilView(s_efbDepth, &dsv, &s_efbDSV);
    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
    srvd.Format = DXGI_FORMAT_R32_FLOAT;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    g_device->CreateShaderResourceView(s_efbDepth, &srvd, &s_efbDepthSRV);
    LOG_INFO("dynscale: EFB {}x -> {}x after sustained unique_xfb under 50", prev, s_scale);
}

void Render_NotePlaybackRate(float uniqueXfb, uint32_t drawsPerXfb)
{
    // Scale 1 raised neither heavy unique_xfb (about 30 vs about 39 at scale 2)
    // nor the guest-CPU gap, so the drop stays opt-in.
    static int enabled = -1;
    if (enabled < 0)
    {
        const char* e = std::getenv("SCR_DYNSCALE");
        enabled = (e && e[0] == '1') ? 1 : 0;
    }
    if (!enabled) return;
    if (s_scaleLive.load(std::memory_order_relaxed) <= 1) return;
    if (uniqueXfb < 50.f && drawsPerXfb >= 800)
    {
        if (++s_lowUniqueWindows >= 6)
        {
            s_lowUniqueWindows = 0;
            s_scaleDropTo.store(s_scaleLive.load(std::memory_order_relaxed) - 1, std::memory_order_relaxed);
        }
    }
    else
        s_lowUniqueWindows = 0;
}

static void ApplyPendingScaleDrop()
{
    const int next = s_scaleDropTo.exchange(0, std::memory_order_relaxed);
    if (next >= 1 && next < s_scale)
        ResizeEfb(next);
}

static bool PeekReadback(int slot)
{
    D3D11_MAPPED_SUBRESOURCE mc, md;
    if (g_ctx->Map(s_peekStage[slot][0], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &mc) != S_OK) return false;
    if (g_ctx->Map(s_peekStage[slot][1], 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &md) != S_OK)
    {
        g_ctx->Unmap(s_peekStage[slot][0], 0);
        return false;
    }
    std::lock_guard lk(s_peekMutex);
    if (s_peekMap.slot >= 0)
    {
        g_ctx->Unmap(s_peekStage[s_peekMap.slot][0], 0);
        g_ctx->Unmap(s_peekStage[s_peekMap.slot][1], 0);
    }
    s_peekMap.slot = slot;
    s_peekMap.color = (const uint8_t*)mc.pData;
    s_peekMap.depth = (const uint8_t*)md.pData;
    s_peekMap.colorPitch = mc.RowPitch;
    s_peekMap.depthPitch = md.RowPitch;
    s_peekMap.scale = s_scale;
    return true;
}

// GX thread, at the end of a frame (before the XFB copy clears the EFB).
static void EFBPeek_FrameEnd()
{
    if (s_peekIdleFrames.fetch_add(1) > 120) return;   // the game is not peeking: no cost
    if (!s_peekStage[0][0])
    {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = EFB_W * s_scale;
        td.Height = EFB_H * s_scale;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_STAGING;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (int i = 0; i < 2; i++)
        {
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
            g_device->CreateTexture2D(&td, nullptr, &s_peekStage[i][0]);
            td.Format = DXGI_FORMAT_R32_TYPELESS;
            g_device->CreateTexture2D(&td, nullptr, &s_peekStage[i][1]);
        }
    }
    Flush();
    int prev = s_peekSlot ^ 1;
    if (s_peekPending[prev] && PeekReadback(prev)) s_peekPending[prev] = false;
    // A slot still held mapped (its successor's readback was not ready) is skipped
    // this frame; peeks keep reading it until a newer snapshot is mapped.
    if (!s_peekPending[s_peekSlot] && s_peekMap.slot != s_peekSlot)
    {
        g_ctx->CopyResource(s_peekStage[s_peekSlot][0], s_efbColor);
        g_ctx->CopyResource(s_peekStage[s_peekSlot][1], s_efbDepth);
        s_peekPending[s_peekSlot] = true;
    }
    s_peekSlot ^= 1;
}

// Game thread (MMIO); no GPU access.
uint32_t EFB_Read32(uint32_t ea)
{
    s_peekIdleFrames = 0;
    uint32_t x = (ea >> 2) & 0x3FF, y = (ea >> 12) & 0x3FF;
    if (x >= EFB_W || y >= EFB_H) return 0;
    bool depth = (ea & 0x00400000) != 0;
    std::lock_guard lk(s_peekMutex);
    const PeekMap& m = s_peekMap;
    if (m.slot < 0) return depth ? 0x00FFFFFF : 0xFF000000;   // no snapshot yet
    const size_t sx = (size_t)x * m.scale + m.scale / 2, sy = (size_t)y * m.scale + m.scale / 2;
    if (depth)
    {
        float d;
        std::memcpy(&d, m.depth + sy * m.depthPitch + sx * 4, 4);
        return (uint32_t)std::clamp(d * 16777216.0f, 0.0f, 16777215.0f);
    }
    uint32_t c;   // R,G,B,A bytes
    std::memcpy(&c, m.color + sy * m.colorPitch + sx * 4, 4);
    uint32_t r = c & 0xFF, g = (c >> 8) & 0xFF, b = (c >> 16) & 0xFF, a = c >> 24;
    if (PixelFormat() != 1) a = 0xFF;
    return (a << 24) | (r << 16) | (g << 8) | b;
}

void EFB_Write32(uint32_t, uint32_t) {}

// A202: stubs for post-A7v GX call sites (A140/A102/A104) against restored D3D11 renderer.
void Render_ClearA140DlLayoutPtr() {}
void Render_A140NoteTexStateChange() {}
void Render_InvalidateMaterialSnapCache() {}
void Render_LogMatSnapStats(const char* tag)
{
    (void)tag;
}
void Render_LogA104CopyStats(const char* tag)
{
    (void)tag;
}
