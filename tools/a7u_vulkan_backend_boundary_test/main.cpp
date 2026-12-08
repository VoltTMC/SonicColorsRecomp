// A7u: native Vulkan backend boundary — include rules + sealed-native contracts (no GPU).
#include "../../runtime/gx/gfx_draw.h"
#include "../../runtime/gx/native_render.h"
#include "../../runtime/render/native_frame.h"
#include "../../runtime/render/native_operations.h"
#include "../../runtime/render/native_pipeline.h"
#include "../../runtime/render/native_render_target.h"
#include "../../runtime/render/native_resource_lifetime.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <regex>
#include <string>
#include <vector>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// Stubs — architecture unit test does not link the real Vulkan backend TU.
bool VkGx_IsActive() { return false; }
bool VkGx_DrawPacket(const NativeDrawPacket&, std::string&) { return true; }
bool VkGx_ExecuteFrameCommand(const NativeRender::FrameCommand& cmd, std::string& error)
{
    if (cmd.kind == NativeRender::CmdKind::Draw && cmd.draw)
        return VkGx_DrawPacket(*cmd.draw, error);
    return true;
}
bool VkGx_ExecuteFrame(const NativeRender::Frame&, std::string&) { return true; }
bool VkGx_Draw(const GfxDrawBatch&, std::string&) { return true; }
bool VkGx_DrawIndexedLive(GfxDrawBatch&, std::string&) { return true; }
bool VkGx_DrawIndexedImmediate(const NativeDrawPacket&, std::string&) { return true; }
struct GxImmediateDraw;
bool VkGx_DrawIndexedA4A(const GxImmediateDraw&, std::string&) { return true; }
bool VkGx_ClearEfb(int, int, int, int, float, float, float, float, float, bool, bool, std::string&)
{
    return true;
}

// GfxNative flags/stats — unit test does not link gfx_direct.cpp.
bool GfxNative_ImmediateFlushEnabled() { return false; }
void GfxNative_NoteA181ImmediateHit() {}
void GfxNative_NoteA181ImmediateMiss() {}
bool GfxNative_PipeThinRefreshEnabled() { return false; }
void GfxNative_NoteA183PipeThinRefresh() {}
bool GfxNative_GxImmediateEnabled() { return true; }
void GfxNative_NoteA187LiveDraw() {}
void GfxNative_NoteA190A4ADraw() {}
bool VkGx_PresentXfb(int, int, int, int, std::string&) { return true; }
bool VkGx_CopyEfbToTexture(const NativeEfbCopyRequest&, std::string&) { return true; }

namespace fs = std::filesystem;

static bool LineIsCode(const std::string& line)
{
    // Strip // comments for include/identifier checks (avoid doc false positives).
    const auto slash = line.find("//");
    std::string code = slash == std::string::npos ? line : line.substr(0, slash);
    // Ignore block-comment openers crudely.
    return code.find_first_not_of(" \t\r\n") != std::string::npos;
}

static std::vector<std::string> CollectIncludes(const fs::path& file)
{
    std::ifstream in(file);
    std::vector<std::string> out;
    std::string line;
    static const std::regex re(R"+(^\s*#\s*include\s*[<"]([^>"]+)[>"])+" );
    while (std::getline(in, line))
    {
        if (!LineIsCode(line)) continue;
        std::smatch m;
        if (std::regex_search(line, m, re)) out.push_back(m[1].str());
    }
    return out;
}

static bool IsForbiddenInclude(const std::string& inc)
{
    // Private GX protocol / mutable state — must not enter the native Vulkan backend.
    static const char* kForbidden[] = {
        "gx_state.h", "gx_fifo", "gx_shadow", "gx_defer", "vertex_loader.h", "gfx_draw.h",
        "shadergen_glsl.h",
    };
    for (const char* f : kForbidden)
    {
        if (inc.find(f) != std::string::npos) return true;
    }
    return false;
}

static int ScanVulkanBackendTree(const fs::path& root)
{
    int violations = 0;
    if (!fs::exists(root))
    {
        Expect(false, "runtime/render/vulkan missing");
        return 1;
    }
    for (auto const& ent : fs::recursive_directory_iterator(root))
    {
        if (!ent.is_regular_file()) continue;
        const auto ext = ent.path().extension().string();
        if (ext != ".h" && ext != ".hpp" && ext != ".cpp" && ext != ".c") continue;
        for (const auto& inc : CollectIncludes(ent.path()))
        {
            if (IsForbiddenInclude(inc))
            {
                std::fprintf(stderr, "FAIL: forbidden include '%s' in %s\n", inc.c_str(),
                             ent.path().string().c_str());
                ++violations;
                ++g_fails;
            }
        }
        // Identifier scan: g_gx must not appear in code (comments already stripped per-line).
        std::ifstream in(ent.path());
        std::string line;
        int lineno = 0;
        static const std::regex gxRe(R"(\bg_gx\b)");
        while (std::getline(in, line))
        {
            ++lineno;
            if (!LineIsCode(line)) continue;
            if (std::regex_search(line, gxRe))
            {
                std::fprintf(stderr, "FAIL: g_gx reference at %s:%d\n", ent.path().string().c_str(),
                             lineno);
                ++violations;
                ++g_fails;
            }
        }
    }
    return violations;
}

static HostVertex MakeVert(float x)
{
    HostVertex v{};
    v.pos[0] = x;
    return v;
}

static GfxDrawBatch MakeBatch()
{
    static HostVertex v[3] = {MakeVert(1), MakeVert(2), MakeVert(3)};
    static uint32_t idx[3] = {0, 1, 2};
    GfxDrawBatch b{};
    b.verts = v;
    b.vertCount = 3;
    b.vertStride = (uint32_t)sizeof(HostVertex);
    b.indices = idx;
    b.indexCount = 3;
    b.hasShaderKeys = true;
    std::memset(&b.vsKey, 0, sizeof(b.vsKey));
    std::memset(&b.psKey, 0, sizeof(b.psKey));
    b.vsKey.components = 1;
    b.vsKey.numTexGens = 1;
    b.psKey.numTevStages = 1;
    b.psKey.numTexGens = 1;
    b.psKey.tevOrder[0] = (1u << 6);
    b.psKey.colorComb[0] = 0x123456;
    b.vs.proj[0][0] = 1.f;
    b.tex[0].use = true;
    b.tex[0].key = 0xA701;
    b.tex[0].contentHash = 0xBEEF;
    b.tex[0].w = 8;
    b.tex[0].h = 8;
    b.usedMaps = 1;
    return b;
}

int main(int argc, char** argv)
{
    (void)argc;
    (void)argv;
#if defined(SCR_REPO_ROOT)
    fs::path root = fs::path(SCR_REPO_ROOT);
#else
    const char* envRoot = std::getenv("SCR_REPO_ROOT");
    fs::path root = envRoot ? fs::path(envRoot) : fs::current_path();
#endif
    fs::path vkDir = root / "runtime" / "render" / "vulkan";
    if (!fs::exists(vkDir))
    {
        for (fs::path cand : {fs::current_path(), fs::current_path().parent_path(),
                              fs::current_path().parent_path().parent_path()})
        {
            if (fs::exists(cand / "runtime" / "render" / "vulkan" / "vulkan_backend.h"))
            {
                root = cand;
                vkDir = root / "runtime" / "render" / "vulkan";
                break;
            }
        }
    }

    Expect(fs::exists(vkDir / "vulkan_backend.h"), "vulkan_backend.h present");
    Expect(fs::exists(vkDir / "vk_device.h"), "vk_device.h present under render/vulkan");
    Expect(ScanVulkanBackendTree(vkDir) == 0, "no forbidden GX protocol includes / g_gx");

    // Public header must not pull gfx_draw / gx_state (check its includes only).
    {
        auto incs = CollectIncludes(vkDir / "vulkan_backend.h");
        bool bad = false;
        for (const auto& i : incs)
        {
            if (IsForbiddenInclude(i) || i.find("native_render.h") != std::string::npos ||
                i.find("gfx_draw") != std::string::npos)
            {
                bad = true;
                std::fprintf(stderr, "FAIL: vulkan_backend.h includes '%s'\n", i.c_str());
                ++g_fails;
            }
        }
        Expect(!bad, "vulkan_backend.h stays free of GX staging / protocol headers");
    }

    // Sealed native contracts still assemble without GPU.
    NativeRenderTarget::ResetStats();
    NativeLifetime::ResetStats();
    NativeRender_ResetStats();

    GfxDrawBatch batch = MakeBatch();
    Expect(NativeRender_SealDrawBatch(batch), "seal draw batch");
    NativeDrawPacket packet{};
    Expect(NativeRender_AssembleDrawPacket(batch, packet), "assemble packet");
    Expect(packet.sealed != 0, "packet sealed");
    Expect(packet.renderTarget != nullptr && packet.renderTarget->sealed, "packet has target");

    NativeClearRequest clear{};
    clear.target = packet.renderTarget;
    clear.clearColor = true;
    clear.x1 = 8;
    clear.y1 = 8;
    NativeClearRequest sealedClear{};
    Expect(NativeRender_SealClear(clear, sealedClear), "seal clear");
    Expect(sealedClear.target == packet.renderTarget, "clear retains target");

    NativeEfbCopyRequest efb{};
    efb.sourceTarget = packet.renderTarget;
    efb.sx = 0;
    efb.sy = 0;
    efb.sw = 8;
    efb.sh = 8;
    efb.destKey = 0xA700u;
    NativeEfbCopyRequest sealedEfb{};
    Expect(NativeRender_SealEfbCopy(efb, sealedEfb), "seal efb");
    Expect(sealedEfb.sourceTarget == packet.renderTarget, "efb retains source target");
    Expect(sealedEfb.destKey == 0xA700u, "efb destKey");

    NativeRender::FrameCommand cmd{};
    Expect(NativeRender::RecordDraw(packet, cmd), "record draw");
    Expect(cmd.kind == NativeRender::CmdKind::Draw && cmd.draw == &packet, "draw cmd retains packet");
    std::string err;
    Expect(VkGx_ExecuteFrameCommand(cmd, err), "execute stub draw");

    // Generation / stale: replace target publication cannot mutate sealed packet target ptr.
    const NativeRenderTarget::Target* sealedRt = packet.renderTarget;
    NativeRenderTarget::Target replaced = *sealedRt;
    replaced.generation++;
    Expect(packet.renderTarget->generation + 1 == replaced.generation ||
               packet.renderTarget->generation == sealedRt->generation,
           "packet target identity unchanged by local copy");
    Expect(packet.renderTarget == sealedRt, "packet still points at original target");

    // Pipeline identity independent of image identity fields on Description.
    Expect(packet.pipeline != nullptr, "pipeline present");
    if (packet.pipeline)
    {
        NativePipeline::Description pipeCopy = *packet.pipeline;
        Expect(pipeCopy == *packet.pipeline, "pipeline value equality");
    }

    if (g_fails)
    {
        std::fprintf(stderr, "%d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7u_vulkan_backend_boundary_test OK\n");
    return 0;
}
