// A97: Vulkan backend must not read g_gx.bp.
#include <cstdio>
#include <fstream>
#include <string>
static int Fail(const char* m) { std::printf("fail: %s\n", m); return 1; }
int main() {
    const char* paths[] = {"../runtime/render/vulkan/vulkan_backend.cpp",
                           "runtime/render/vulkan/vulkan_backend.cpp",
                           "../../runtime/render/vulkan/vulkan_backend.cpp"};
    for (const char* p : paths) {
        std::ifstream in(p);
        if (!in) continue;
        std::string s((std::istreambuf_iterator<char>(in)), {});
        if (s.find("g_gx.bp") != std::string::npos) return Fail("vk bp");
        std::printf("scr_a97_vulkan_no_gx_bp_dependency_test OK\n");
        return 0;
    }
    return Fail("missing vk");
}
