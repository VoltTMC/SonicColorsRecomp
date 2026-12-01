// A7v: legacy renderer=d3d11 / invalid → vulkan; unrelated keys preserved (string-level).
#include "../../runtime/gx/gfx_backend.h"

#include <cstdio>
#include <cstring>
#include <string>

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

// Minimal ini migration: rewrite renderer= line; keep others.
static std::string MigrateRendererIni(const std::string& in)
{
    std::string out;
    size_t i = 0;
    bool sawRenderer = false;
    while (i < in.size())
    {
        size_t nl = in.find('\n', i);
        if (nl == std::string::npos) nl = in.size();
        std::string line = in.substr(i, nl - i);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("renderer", 0) == 0 || line.rfind("Renderer", 0) == 0)
        {
            // key = value
            size_t eq = line.find('=');
            if (eq != std::string::npos)
            {
                std::string val = line.substr(eq + 1);
                while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
                (void)Gfx_ParseBackend(val.c_str()); // always vulkan
                out += "renderer = vulkan\n";
                sawRenderer = true;
                i = nl + (nl < in.size() ? 1 : 0);
                continue;
            }
        }
        out.append(in, i, nl - i);
        if (nl < in.size()) out.push_back('\n');
        i = nl + (nl < in.size() ? 1 : 0);
    }
    if (!sawRenderer) out += "renderer = vulkan\n";
    return out;
}

static bool HasLine(const std::string& s, const char* needle)
{
    return s.find(needle) != std::string::npos;
}

int main()
{
    Expect(Gfx_WasLegacyD3D11Name("d3d11"), "legacy name");
    Expect(Gfx_ParseBackend("d3d11") == GfxBackendKind::Vulkan, "parse d3d11→vk");
    Expect(Gfx_ParseBackend("bogus") == GfxBackendKind::Vulkan, "parse bogus→vk");

    const std::string legacy =
        "window_width = 1600\n"
        "renderer = d3d11\n"
        "anisotropy = 8\n"
        "gpu_adapter = luid:deadbeef\n";
    std::string mig = MigrateRendererIni(legacy);
    Expect(HasLine(mig, "renderer = vulkan"), "migrated renderer");
    Expect(HasLine(mig, "window_width = 1600"), "kept width");
    Expect(HasLine(mig, "anisotropy = 8"), "kept aniso");
    Expect(HasLine(mig, "gpu_adapter = luid:deadbeef"), "kept adapter line (loader clears luid separately)");
    Expect(!HasLine(mig, "renderer = d3d11"), "no d3d11 renderer left");

    const std::string invalid =
        "vsync = true\n"
        "renderer = potato\n";
    mig = MigrateRendererIni(invalid);
    Expect(HasLine(mig, "renderer = vulkan"), "invalid→vulkan");
    Expect(HasLine(mig, "vsync = true"), "kept vsync");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7v_renderer_configuration_migration_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7v_renderer_configuration_migration_test: ok\n");
    return 0;
}
