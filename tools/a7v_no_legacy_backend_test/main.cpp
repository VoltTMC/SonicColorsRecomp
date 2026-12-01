// A7v: fail if the app target re-gains D3D11/DXGI/dxvk/vkd3d link libs or those sources.
#include <cstdio>
#include <fstream>
#include <string>

#ifndef SCR_REPO_ROOT
#error SCR_REPO_ROOT required
#endif

static int g_fails = 0;
static void Expect(bool ok, const char* msg)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", msg);
        ++g_fails;
    }
}

static std::string Slurp(const std::string& path)
{
    std::ifstream f(path);
    if (!f) return {};
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

static bool Contains(const std::string& hay, const char* needle)
{
    return hay.find(needle) != std::string::npos;
}

int main()
{
    const std::string root = SCR_REPO_ROOT;
    const std::string cmake = Slurp(root + "/CMakeLists.txt");
    Expect(!cmake.empty(), "read CMakeLists.txt");

    // Link / FetchContent regressions
    Expect(!Contains(cmake, "FetchContent_Declare(dxvk"), "no dxvk FetchContent");
    Expect(!Contains(cmake, "ExternalProject_Add(vkd3d"), "no vkd3d ExternalProject");
    Expect(!Contains(cmake, "imgui_impl_dx11.cpp"), "no imgui_impl_dx11");
    Expect(Contains(cmake, "imgui_impl_sdlrenderer3.cpp"), "imgui_impl_sdlrenderer3 present");
    Expect(!Contains(cmake, "d3d11 dxgi d3dcompiler") && !Contains(cmake, "target_link_libraries(dxvk"),
           "no d3d11/dxgi/d3dcompiler/dxvk app link libs");
    Expect(!Contains(cmake, "vkd3d_shader"), "no vkd3d_shader app link");

    // Source exclusions / absence of live D3D includes in game/UI entrypoints
    auto checkNo = [&](const char* rel, const char* bad) {
        const std::string t = Slurp(root + "/" + rel);
        Expect(!t.empty(), rel);
        Expect(!Contains(t, bad), (std::string(rel) + " lacks " + bad).c_str());
    };
    checkNo("runtime/ui/launcher.cpp", "imgui_impl_dx11");
    checkNo("runtime/ui/launcher.cpp", "<d3d11.h>");
    checkNo("runtime/ui/overlay.h", "<d3d11.h>");
    checkNo("runtime/gx/video.h", "ID3D11");
    {
        const std::string t = (root + "/runtime/gx/gfx_backend.h");
        const std::string h = Slurp(t);
        Expect(!h.empty(), "gfx_backend.h");
        Expect(!Contains(h, "GfxBackendKind::D3D11") && !Contains(h, "D3D11 ="), "no D3D11 backend enum");
    }

    // dxbc_fixup must not be an app source (excluded in CMake); file may remain in tree.
    Expect(Contains(cmake, "dxbc_fixup"), "CMake mentions dxbc_fixup exclude");

    if (g_fails)
    {
        std::fprintf(stderr, "scr_a7v_no_legacy_backend_test: %d failure(s)\n", g_fails);
        return 1;
    }
    std::printf("scr_a7v_no_legacy_backend_test: ok\n");
    return 0;
}
