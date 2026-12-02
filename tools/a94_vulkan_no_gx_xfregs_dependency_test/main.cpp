// A94: Vulkan backend must not read g_gx.xfregs.
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    const char* paths[] = {
        "../runtime/render/vulkan/vulkan_backend.cpp",
        "runtime/render/vulkan/vulkan_backend.cpp",
        "../../runtime/render/vulkan/vulkan_backend.cpp",
    };
    bool found = false;
    for (const char* p : paths) {
        std::ifstream in(p);
        if (!in) continue;
        found = true;
        std::string s((std::istreambuf_iterator<char>(in)), {});
        if (s.find("g_gx.xfregs") != std::string::npos) return Fail("vk xfregs");
        if (s.find("XF_PROJECTION") != std::string::npos && s.find("g_gx") != std::string::npos)
            return Fail("vk proj");
        break;
    }
    if (!found) return Fail("missing vk");
    std::printf("scr_a94_vulkan_no_gx_xfregs_dependency_test OK\n");
    return 0;
}
