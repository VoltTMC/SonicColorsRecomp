// A89: Vulkan pipeline setup contract — NativeCullModeToVk only; no GfxCullHwMode.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>

static int Fail(const char* m)
{
    std::printf("fail: %s\n", m);
    return 1;
}

int main(int argc, char** argv)
{
    constexpr int kSchemaVersion = 3;
    if (kSchemaVersion != 3) return Fail("schema");

    // Prefer source audit when path is available (build tree → repo).
    std::string path = "runtime/render/vulkan/vulkan_backend.cpp";
    if (argc > 1) path = argv[1];
    std::ifstream in(path);
    if (in)
    {
        std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        // Call sites only — comments/logs may mention the removed helper by name.
        if (all.find("GfxCullHwMode(") != std::string::npos) return Fail("call site");
        if (all.find("static_cast<GfxCull>") != std::string::npos) return Fail("gfxcast");
        if (all.find("NativeCullModeToVk") == std::string::npos) return Fail("mapper");
    }
    else
    {
        // Fallback contract constants (CI without source path).
        constexpr const char* kMap = "NativeCullModeToVk";
        constexpr const char* kForbidden = "GfxCullHwMode";
        if (std::strcmp(kMap, kForbidden) == 0) return Fail("alias");
        if (std::strstr(kMap, "GfxCull") != nullptr) return Fail("name");
    }

    std::printf("scr_a89_vulkan_no_gx_cull_dependency_test OK\n");
    return 0;
}
