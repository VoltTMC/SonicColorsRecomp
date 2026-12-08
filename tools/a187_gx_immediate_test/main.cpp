#include <cstdio>
#include <fstream>
#include <string>

static bool Has(const std::string& s, const char* n) { return s.find(n) != std::string::npos; }

int main()
{
    std::ifstream native("runtime/gx/gfx_native.h");
    std::string n((std::istreambuf_iterator<char>(native)), std::istreambuf_iterator<char>());
    std::ifstream ren("runtime/gx/renderer.cpp");
    std::string r((std::istreambuf_iterator<char>(ren)), std::istreambuf_iterator<char>());
    std::ifstream vk("runtime/gx/vk/vk_gx.h");
    std::string v((std::istreambuf_iterator<char>(vk)), std::istreambuf_iterator<char>());
    if (!Has(n, "SCR_A187_GX_IMMEDIATE") || !Has(n, "GfxNative_GxImmediateEnabled"))
    {
        std::printf("scr_a187_gx_immediate_test FAIL decls\n");
        return 1;
    }
    if (!Has(v, "VkGx_DrawIndexedLive") || !Has(r, "VkGx_DrawIndexedLive"))
    {
        std::printf("scr_a187_gx_immediate_test FAIL live draw wiring\n");
        return 1;
    }
    std::printf("scr_a187_gx_immediate_test OK\n");
    return 0;
}
